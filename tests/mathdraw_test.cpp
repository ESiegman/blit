// TeX's math drawn (mathdraw.hpp): a formula tidied for MicroTeX, laid out
// (fractions, roots, matrices, integrals, aligned equations) and painted;
// what cannot be drawn, said; text made to be hard on a parser refused, on
// the stack a thread has on a Mac; its place among cells; and the
// Markdown preview's rows with it (markdown.hpp).
#include <pthread.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "markdown.hpp"
#include "mathdraw.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string tidy(std::string_view tex) {
    std::string out, why;
    return math_tidy(tex, &out, &why) ? out : "no: " + why;
}

static MathShape shape(std::string_view tex, bool display = true) {
    MathShape s;
    std::string why;
    if (!math_shape(tex, display, &s, &why)) check(std::string(tex), why, "drawn");
    return s;
}

static std::string why_not(std::string_view tex) {
    MathShape s;
    std::string why;
    return math_shape(tex, true, &s, &why) ? "drawn" : why;
}

static bool near(float a, float b) { return std::abs(a - b) < 0.03f; }

// Rows as text, a formula's place and size after each it is on: "@column part/rows".
static std::string rows_of(std::string_view md, u32 width, const MdMathFn& math) {
    std::string out;
    for (const MdRow& r : md_render(md, width, {}, {}, {}, kMdAllGlyphs, math)) {
        std::string line;
        for (const MdRun& run : r.runs) line += run.text;
        while (line.ends_with(' ')) line.pop_back();
        for (const MdPic& p : r.pics) line += " @" + std::to_string(p.col) + " " + std::to_string(p.part + 1) + "/" + std::to_string(p.rows);
        out += line + "|";
    }
    return out;
}

// Each a formula that would take a parser with no bounds a very long time,
// a very deep stack or a great deal of memory.
static void* hard(void*) {
    auto times = [](std::string_view s, size_t n) {
        std::string out;
        while (n--) out += s;
        return out;
    };
    const std::vector<std::string> all = {
        times("\\sqrt", 1500) + "x", times("\\frac", 1500) + "x", "x" + times("_1", 4000), "x" + times("^1", 4000), "x" + times("\"", 8000), "x" + times("'", 8000),
        times("{", 31) + "x" + times("}", 31), times("\\left(", 31) + "x" + times("\\right)", 31), times("\\begin{matrix}", 31) + "x" + times("\\end{matrix}", 31),
        times("\\sqrt{", 31) + "x" + times("}", 31), times("\\overbrace{", 31) + "x" + times("}", 31), times("\\xrightarrow{", 31) + "x" + times("}", 31), times("&", 8000), times("\\\\", 4000),
        "\\begin{matrix}" + times("&", 2000) + times("\\\\", 2000) + "\\end{matrix}", times("\\rule{390em}{390em}", 400), times("\\color{red}", 700) + "x", times("\\not", 2000) + "x",
        "\\begin{array}{*{99999999}{c}}x\\end{array}", "\\begin{array}{c}\\multicolumn{99999999}{c}{x}\\end{array}", "\\begin{array}{c}\\multirow{2147483647}{*}{x}\\\\y\\end{array}", "\\begin{array}{c}\\multirow{-99999999}{*}{x}\\end{array}",
        "\\left(\\rule{1em}{399em}\\right)", "\\hspace{1e30em}x", "\\text{$$}", "\\text{$", "\\"};
    for (const std::string& tex : all) {
        MathShape s;
        std::string why;
        for (const bool display : {false, true})
            if (!math_shape(tex, display, &s, &why)) check("why it is not drawn", !why.empty());
    }
    return nullptr;
}

int main() {
    check("as it is", tidy("\\frac{a}{b}"), "\\frac{a}{b}");
    check("a comment, a label, a number left out", tidy("a % no {\n+ b \\label{eq:x} \\nonumber"), "a + b   ");
    check("environments with no star", tidy("\\begin{align*}a&=b\\end{align*}"), "\\begin{align}a&=b\\end{align}");
    check("rows with nothing round them", tidy("a &= b \\\\ c &= d"), "\\begin{aligned}a &= b \\\\ c &= d\\end{aligned}");
    check("rows in the middle", tidy("a \\\\ b"), "\\begin{gathered}a \\\\ b\\end{gathered}");
    check("a colour to the end of its group", tidy("{\\color{red} x} y"), "{\\fgcolor{red}{ x}} y");
    check("an equation's number", tidy("x \\tag{3}"), "x \\qquad\\text{(3)}");
    check("operators as they are typed", tidy("a \xE2\x89\xA4 b \\text{ \xE2\x89\xA4 }"), "a \\leq  b \\text{ \xE2\x89\xA4 }");
    check("nothing", tidy(" % only this"), "no: nothing to draw");
    check("a brace", tidy("{a"), "no: a { with no }");
    check("another", tidy("a}"), "no: a } that closes nothing");
    check("left", tidy("\\left( a"), "no: a \\left with no \\right");
    check("an environment", tidy("\\begin{matrix} a \\end{pmatrix}"), "no: an \\end{pmatrix} that ends nothing");
    check("a command that changes others", tidy("\\newcommand{\\x}{y}"), "no: \\newcommand is not taken");

    // Laid out as TeX does, in ems.
    const MathShape x = shape("x"), frac = shape("\\frac{a}{b}"), small = shape("\\frac{a}{b}", false);
    check("a letter", x.ascent > 0.4f && x.ascent < 0.6f && x.descent < 0.1f && x.pieces.size() == 1);
    check("a fraction is two letters and a bar", frac.pieces.size() == 3 && frac.ascent > 1 && frac.descent > 0.5f);
    size_t bars = 0;
    for (const MathShape::Piece& p : frac.pieces) bars += p.rule;
    check("its bar", bars == 1);
    check("smaller in a line of text", small.ascent + small.descent < 0.85f * (frac.ascent + frac.descent));
    const MathShape matrix = shape("\\begin{pmatrix} a & b \\\\ c & d \\end{pmatrix}");
    check("a matrix: four letters, brackets as tall", matrix.pieces.size() >= 6 && matrix.ascent + matrix.descent > 2);
    const MathShape integral = shape("\\int_0^\\infty e^{-x^2} dx = \\frac{\\sqrt{\\pi}}{2}");
    check("an integral, taller than a line", integral.ascent > 1 && integral.descent > 0.7f && integral.width > 6);
    const MathShape sum = shape("\\sum_{i=1}^n i"), beside = shape("\\sum_{i=1}^n i", false);
    check("a sum's limits over and under it, beside it in a line of text", sum.ascent + sum.descent > beside.ascent + beside.descent + 0.5f && sum.width < beside.width);
    const MathShape aligned = shape("\\begin{align} a &= b + c \\\\ d + e + f &= g \\end{align}");
    // (Both = start at one place: the rows' pieces that do.)
    check("aligned at the &", aligned.ascent + aligned.descent > 2 && near(shape("a &= b + c \\\\ d + e + f &= g").width, aligned.width));
    check("a formula is the same after others", near(shape("\\frac{a}{b}").width, frac.width) && shape("\\sin x").pieces.size() == shape("{\\sin} x \\sin x").pieces.size() / 2);
    bool red = false;
    for (const MathShape::Piece& p : shape("a {\\color{red} b}").pieces) red = red || (p.own_colour && p.rgba[0] > 0.9f && p.rgba[1] < 0.1f);
    check("a colour of its own", red);
    for (const char* tex : {"\\mathbb{R}^n \\to \\mathcal{L}", "\\begin{cases} 1 & x > 0 \\\\ 0 & \\text{otherwise} \\end{cases}", "\\left[ \\frac{x}{y} \\right]_0^1", "\\hat{x} \\vec{v} \\overline{AB} \\underbrace{a+b}_{c}",
                            "\\begin{vmatrix} a & b \\\\ c & d \\end{vmatrix}", "\\lim_{x \\to 0} \\frac{\\sin x}{x}", "\\binom{n}{k} \\equiv 1 \\pmod{p}", "\\oint_C \\mathbf{F} \\cdot d\\mathbf{r}", "\\operatorname*{argmax}_\\theta L", "\\bra{\\psi} \\hbar \\ket{\\phi}"})
        check(tex, shape(tex).width > 1);
    check("a command it does not know", why_not("\\foo x"), "\\foo is not a command blit knows");
    check("an environment", why_not("\\begin{foo}x\\end{foo}"), "no environment is named foo");
    check("letters its font has not", why_not("\\text{\xE6\x97\xA5\xE6\x9C\xAC}").starts_with("no letters for"));
    check("one too long", why_not(std::string(9000, 'x')), "a formula this long is not drawn");
    check("one too large", why_not("\\rule{9999em}{1em}"), "too large to draw");

    pthread_attr_t attr;
    pthread_attr_init(&attr);
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    pthread_attr_setstacksize(&attr, 512 << 10);
#endif
    pthread_t t;
    if (pthread_create(&t, &attr, hard, nullptr) == 0) pthread_join(t, nullptr);
    else check("a thread", false);

    // Painted: the ink given, the same pixels on every system.
    MathLook look;
    look.em = 26, look.cell_w = 16, look.cell_h = 34, look.baseline = 26;
    look.ink[0] = 1, look.ink[1] = 0.5f, look.ink[2] = 0;
    MathPicture p;
    std::string why;
    check("drawn", math_picture("x^2", false, look, &p, &why));
    check("in a line of text, on the line's own row", std::to_string(p.cols) + "x" + std::to_string(p.rows) + " on " + std::to_string(p.text_row), "2x1 on 0");
    bool ink = false, other = false;
    for (size_t i = 0; i + 3 < p.rgba.size(); i += 4)
        if (p.rgba[i + 3] == 255) (p.rgba[i] == 255 && p.rgba[i + 1] >= 127 && p.rgba[i + 1] <= 128 && p.rgba[i + 2] == 0 ? ink : other) = true;
    check("in its ink alone", ink && !other);
    check("a tall one", math_picture("\\begin{pmatrix} a \\\\ b \\\\ c \\end{pmatrix}", false, look, &p, &why));
    check("has rows above and below the line's", p.rows == 3 && p.text_row == 1);
    check("a wide one", math_picture("a + b + c + d + e + f + g", true, look, &p, &why));
    const u32 wide = p.cols;
    look.room = wide * 2 / 3;
    check("made smaller to fit", math_picture("a + b + c + d + e + f + g", true, look, &p, &why) && p.cols == look.room);
    look.room = wide / 3;
    check("not past reading", !math_picture("a + b + c + d + e + f + g", true, look, &p, &why) && why == "too wide to draw here");
    look.room = 0;
    math_picture("\\int_0^1 \\frac{\\sqrt{x}}{2} dx \\le \\begin{bmatrix} \\alpha & 0 \\\\ 0 & \\beta \\end{bmatrix}", true, look, &p, &why);
    u64 h = 1469598103934665603ull;
    for (const u8 b : p.rgba) h = (h ^ b) * 1099511628211ull;
    char hash[80];
    std::snprintf(hash, sizeof hash, "%dx%d %016llx", p.w, p.h, static_cast<unsigned long long>(h));
    check("the same pixels everywhere", hash, "271x97 022a13e5d4984ce0");

    // The preview's rows with formulas in them: here each is as wide as its
    // TeX is long, one row, or three with a T in it.
    const MdMathFn math = [](std::string_view tex, bool display, u32 room, u8, MdPic* out) {
        if (tex.find('?') != std::string_view::npos) return false;
        const bool tall = tex.find('T') != std::string_view::npos;
        out->src = "math:x";
        out->cols = static_cast<u32>(tex.size()), out->rows = tall ? 3 : 1, out->text_row = tall && !display ? 1 : 0;
        return !display || out->cols <= room;
    };
    check("one in a line", rows_of("so $abc$, and $d$.", 40, math), "so    , and  . @3 1/1 @12 1/1|");
    check("a tall one: a row above it and one below", rows_of("so $aTc$ is\n\nend", 40, math), " @3 1/3|so     is @3 2/3| @3 3/3||end|");
    check("one that is not drawn is text", rows_of("so $a?$", 40, math), "so a?|");
    check("nor one with no room for it", rows_of("$abcdefghijklmnop$", 12, math), "abcdefghijkl|mnop|");
    check("it goes to the next line whole, with what touches it", rows_of("one two ($abcd$).", 14, math), "one two|(    ). @1 1/1|");
    check("a list's mark is on its own line", rows_of("- $T$ x", 40, math), " @2 1/3|\xE2\x80\xA2   x @2 2/3| @2 3/3|");
    check("a table's lines go through its rows", rows_of("| a | b |\n|---|---|\n| $T$ | c |", 40, math),
          "\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xAC\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x90|\xE2\x94\x82 a \xE2\x94\x82 b \xE2\x94\x82|"
          "\xE2\x94\x9C\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xBC\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xA4|"
          "\xE2\x94\x82   \xE2\x94\x82   \xE2\x94\x82 @2 1/3|\xE2\x94\x82   \xE2\x94\x82 c \xE2\x94\x82 @2 2/3|\xE2\x94\x82   \xE2\x94\x82   \xE2\x94\x82 @2 3/3|"
          "\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xB4\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x98|");
    check("on lines of its own, in the middle", rows_of("$$\naT\n$$", 21, math), " @8 1/3| @8 2/3| @8 3/3|");
    check("or its text, too wide for the room", rows_of("$$\nabcdefghijklmnop\n$$", 12, math), "abcdefghijkl|    mnop|");
    std::string said, line;
    for (int k = 0; k < 40; ++k) line += "\xE2\x94\x81";
    for (const MdRow& r : md_render("# The $x^2$ case\n\n$$y^2$$", 40, {}, {}, {}, kMdAllGlyphs, math)) said += md_row_text(r) + "|";
    check("as text, what they say", said, "The x\xC2\xB2 case|" + line + "|math: y\xC2\xB2 4x1|");
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

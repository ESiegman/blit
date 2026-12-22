// TeX's math drawn (mathdraw.hpp), by MicroTeX: its Graphics2D here keeps
// what it is told to draw as shapes in ems, which raster.cpp paints. The
// one file that includes MicroTeX, compiled with exceptions, which it
// reports mistakes with (src/editor/CMakeLists.txt): none leaves this file.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <memory>
#include <mutex>
#include <utility>

#include "atom/atom_basic.h"
#include "box/box.h"
#include "core/formula.h"
#include "env/env.h"
#include "graphic/graphic.h"
#include "microtex.h"
#include "unimath/uni_font.h"
#include "utils/exceptions.h"

#include "compat.hpp"
#include "mathdraw.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kMostText = 8192;    // (a formula's TeX, in bytes)
constexpr size_t kMostDepth = 32;     // (groups, environments and \left inside each other)
constexpr float kMostEms = 400;       // (its width or height: a \rule{9999em}{1em} is not a picture)
constexpr size_t kMostPieces = 20000;

// Commands not taken: they change what later formulas look like, read
// files, or say how MicroTeX itself works.
constexpr std::string_view kNotTaken[] = {
    "DeclareMathOperator", "DeclareMathSizes", "addfont", "arrayrulecolor", "breakEverywhere", "char", "cornersize", "debug", "def", "definecolor",
    "everymath", "fatalIfCmdConflict", "includegraphics", "magnification", "makeatletter", "makeatother", "mathversion", "newcolumntype",
    "newcommand", "newenvironment", "renewcommand", "renewenvironment", "undebug"};
// Commands whose argument goes with them (a place to refer to: there are no references).
constexpr std::string_view kGone[] = {"label"};
// Those whose argument is text.
constexpr std::string_view kWords[] = {"text", "textrm", "textit", "textbf", "textsf", "texttt", "textnormal", "mbox", "intertext"};
// Those that say nothing here.
constexpr std::string_view kNothing[] = {"nonumber", "notag", "allowbreak", "nobreak", "relax"};
// Names MicroTeX has under another.
constexpr std::pair<std::string_view, std::string_view> kSaid[] = {
    {"bm", "\\boldsymbol"}, {"pmb", "\\boldsymbol"}, {"textnormal", "\\text"}, {"dotsm", "\\cdots"},
    {"hbar", "\\hslash"}, {"bra", "\\Bra"}, {"ket", "\\Ket"}, {"braket", "\\Braket"}};
// Characters typed as they are, which MicroTeX would set as letters, with no
// space round them: the commands they are.
constexpr std::pair<u32, std::string_view> kTyped[] = {
    {0xB1, "pm"},       {0xB7, "cdot"},     {0xD7, "times"},    {0xF7, "div"},      {0x2190, "leftarrow"}, {0x2192, "rightarrow"}, {0x2194, "leftrightarrow"},
    {0x21A6, "mapsto"}, {0x21D0, "Leftarrow"}, {0x21D2, "Rightarrow"}, {0x21D4, "Leftrightarrow"}, {0x2208, "in"}, {0x2209, "notin"}, {0x220F, "prod"},
    {0x2211, "sum"},    {0x2212, "minus"},  {0x2213, "mp"},     {0x2218, "circ"},   {0x2223, "mid"},    {0x2225, "parallel"}, {0x2227, "wedge"},
    {0x2228, "vee"},    {0x2229, "cap"},    {0x222A, "cup"},    {0x222B, "int"},    {0x222E, "oint"},   {0x223C, "sim"},      {0x2243, "simeq"},
    {0x2245, "cong"},   {0x2248, "approx"}, {0x2260, "neq"},    {0x2261, "equiv"},  {0x2264, "leq"},    {0x2265, "geq"},      {0x226A, "ll"},
    {0x226B, "gg"},     {0x2282, "subset"}, {0x2283, "supset"}, {0x2286, "subseteq"}, {0x2287, "supseteq"}, {0x2295, "oplus"}, {0x2297, "otimes"},
    {0x22A2, "vdash"},  {0x22A5, "perp"},   {0x22C5, "cdot"},   {0x27F6, "longrightarrow"}, {0x27F9, "Longrightarrow"}, {0x27FA, "Longleftrightarrow"}};
}  // namespace

bool math_tidy(std::string_view tex, std::string* out, std::string* why) {
    out->clear();
    if (tex.size() > kMostText) return *why = "a formula this long is not drawn", false;
    struct Open {
        char kind;  // '{', 'l' (\left), 'b' (\begin)
        std::string name;
        bool words = false;  // what is in it is text (\text{...})
        u32 colours = 0;     // the \color begun in it, which end with it
    };
    u32 colours = 0;  // (and those outside any)
    bool words = false;  // (the next { opens text)
    auto close = [&](u32* begun) { out->append(std::exchange(*begun, 0), '}'); };
    std::vector<Open> open;
    auto in_words = [&] { return std::ranges::any_of(open, [](const Open& o) { return o.words; }); };
    bool rows = false, columns = false;  // (\\ or & outside any environment)
    auto in_environment = [&] { return std::ranges::any_of(open, [](const Open& o) { return o.kind == 'b'; }); };
    // A {group} from `at` (spaces before it left out): what is in it, `at` past it.
    auto group = [&](size_t* at, std::string_view* in) {
        size_t k = *at;
        while (k < tex.size() && (tex[k] == ' ' || tex[k] == '\n')) ++k;
        if (k >= tex.size() || tex[k] != '{') return false;
        const size_t end = tex.find('}', k);
        if (end == std::string_view::npos) return false;
        *in = tex.substr(k + 1, end - k - 1);
        *at = end + 1;
        return true;
    };
    for (size_t i = 0; i < tex.size();) {
        const char c = tex[i];
        if (static_cast<u8>(c) < 0x20 && c != '\n' && c != '\t' && c != '\r') return *why = "a control character", false;
        if (static_cast<u8>(c) >= 0x80) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(tex.data()) + i, tex.size() - i);
            if (!d.len || d.cp == 0xFFFD) return *why = "not UTF-8", false;
            const auto typed = std::ranges::find_if(kTyped, [&](const auto& t) { return t.first == d.cp; });
            if (typed != std::end(kTyped) && !in_words()) *out += "\\" + std::string(typed->second) + " ";
            else out->append(tex.substr(i, d.len));
            i += d.len;
            continue;
        }
        if (c == '%') {  // (a comment, to its line's end)
            const size_t nl = tex.find('\n', i);
            i = nl == std::string_view::npos ? tex.size() : nl + 1;
            continue;
        }
        if (c == '{') {
            open.push_back({'{', {}, std::exchange(words, false)});
        } else if (c == '}') {
            if (open.empty() || open.back().kind != '{') return *why = "a } that closes nothing", false;
            close(&open.back().colours);
            open.pop_back();
        } else if (c == '&') {
            columns = columns || !in_environment();
        } else if (c == '\\') {
            size_t k = i + 1;
            while (k < tex.size() && ((tex[k] >= 'a' && tex[k] <= 'z') || (tex[k] >= 'A' && tex[k] <= 'Z'))) ++k;
            if (k == i + 1) {  // (a symbol's: \{, \\, \,)
                if (k >= tex.size()) return *why = "a \\ at the end", false;
                if (static_cast<u8>(tex[k]) >= 0x80 || static_cast<u8>(tex[k]) < 0x20) return *why = "a \\ before no command", false;
                if (tex[k] == '(' || tex[k] == ')' || tex[k] == '[' || tex[k] == ']') return *why = "math inside math", false;
                if (tex[k] == '|' && !in_words()) {  // (MicroTeX's \| is one bar)
                    *out += "\\Vert ";
                    i = k + 1;
                    continue;
                }
                rows = rows || (tex[k] == '\\' && !in_environment());
                out->append(tex.substr(i, 2));
                i = k + 1;
                continue;
            }
            const std::string_view word = tex.substr(i + 1, k - i - 1);
            if (std::ranges::find(kNotTaken, word) != std::end(kNotTaken)) return *why = "\\" + std::string(word) + " is not taken", false;
            if (std::ranges::find(kNothing, word) != std::end(kNothing)) {
                *out += ' ';
                i = k;
                continue;
            }
            if (std::ranges::find(kGone, word) != std::end(kGone)) {
                std::string_view in;
                if (!group(&k, &in)) return *why = "\\" + std::string(word) + " with nothing after it", false;
                i = k;
                continue;
            }
            if (word == "operatorname" && k < tex.size() && tex[k] == '*') {  // (its limits under it, as \lim's)
                std::string_view in;
                ++k;
                if (!group(&k, &in)) return *why = "\\operatorname* with no name", false;
                *out += "\\mathop{\\mathrm{" + std::string(in) + "}}";
                i = k;
                continue;
            }
            if (word == "color" && (open.empty() || open.back().kind != 'b')) {  // (to the end of what it is in; a table's cell MicroTeX has itself)
                std::string_view in;
                if (!group(&k, &in)) return *why = "\\color with no colour", false;
                *out += (in_words() ? "\\textcolor{" : "\\fgcolor{") + std::string(in) + "}{";
                ++(open.empty() ? colours : open.back().colours);
                i = k;
                continue;
            }
            if (word == "textcolor" && !in_words()) {  // (MicroTeX's sets what it colours as text)
                *out += "\\fgcolor";
                i = k;
                continue;
            }
            if (word == "tag") {  // (an equation's own number, beside it)
                std::string_view in;
                if (k < tex.size() && tex[k] == '*') ++k;
                if (!group(&k, &in)) return *why = "\\tag with nothing after it", false;
                *out += "\\qquad\\text{(" + std::string(in) + ")}";
                i = k;
                continue;
            }
            if (word == "begin" || word == "end") {
                std::string_view in;
                if (!group(&k, &in)) return *why = "\\" + std::string(word) + " with no name", false;
                if (in.ends_with('*')) in.remove_suffix(1);  // (align*: nothing here is numbered)
                if (in.empty() || !std::ranges::all_of(in, [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); }))
                    return *why = "no environment is named that", false;
                if (word == "begin") {
                    open.push_back({'b', std::string(in)});
                } else {
                    if (open.empty() || open.back().kind != 'b' || open.back().name != in) return *why = "an \\end{" + std::string(in) + "} that ends nothing", false;
                    close(&open.back().colours);
                    open.pop_back();
                }
                *out += "\\" + std::string(word) + "{" + std::string(in) + "}";
                i = k;
                if (open.size() > kMostDepth) return *why = "nested too deeply", false;
                continue;
            }
            if (word == "left") {
                open.push_back({'l', {}});
            } else if (word == "right") {
                if (open.empty() || open.back().kind != 'l') return *why = "a \\right with no \\left", false;
                close(&open.back().colours);
                open.pop_back();
            } else if (word == "middle" && (open.empty() || open.back().kind != 'l')) {
                return *why = "a \\middle with no \\left", false;
            }
            words = std::ranges::find(kWords, word) != std::end(kWords);
            const auto said = std::ranges::find_if(kSaid, [&](const auto& s) { return s.first == word; });
            if (said != std::end(kSaid)) *out += std::string(said->second) + (k < tex.size() && std::isalpha(static_cast<u8>(tex[k])) ? " " : "");
            else out->append(tex.substr(i, k - i));
            i = k;
            if (open.size() > kMostDepth) return *why = "nested too deeply", false;
            continue;
        }
        if (open.size() > kMostDepth) return *why = "nested too deeply", false;
        *out += c == '\n' || c == '\t' || c == '\r' ? ' ' : c;
        ++i;
    }
    if (!open.empty()) return *why = open.back().kind == '{' ? "a { with no }" : open.back().kind == 'l' ? "a \\left with no \\right" : "a \\begin{" + open.back().name + "} with no \\end", false;
    close(&colours);
    if (out->find_first_not_of(' ') == std::string::npos) return *why = "nothing to draw", false;
    if (rows || columns) {  // (rows on their own: aligned at their &, else each in the middle)
        const std::string name = columns ? "aligned" : "gathered";
        *out = "\\begin{" + name + "}" + *out + "\\end{" + name + "}";
    }
    return true;
}

namespace {

#if BLIT_HAS_EMBED
constexpr u8 kFont[] = {
#embed "../../third_party/microtex/font/XITSMath-Regular.clm2"
};
#else
constexpr u8 kFont[] = {0};  // (a compiler without #embed, as an older clangd: math stays text)
#endif

// What MicroTeX draws on: the shapes kept, in ems.
class Keeper final : public microtex::Graphics2D {
  public:
    explicit Keeper(MathShape* out) : out_(out) { scale_to(1 / microtex::Env::fixedTextSize()); }
    // The colour the text has (one no formula asks for by name).
    static constexpr microtex::color kInk = 0xFF010204;

    void setColor(microtex::color c) override { colour_ = c; }
    microtex::color getColor() const override { return colour_; }
    void setStroke(const microtex::Stroke& s) override { stroke_ = s; }
    const microtex::Stroke& getStroke() const override { return stroke_; }
    void setStrokeWidth(float w) override { stroke_.lineWidth = w; }
    void setDash(const std::vector<float>& dash) override { dash_ = dash; }
    std::vector<float> getDash() override { return dash_; }
    microtex::sptr<microtex::Font> getFont() const override { return nullptr; }
    void setFont(const microtex::sptr<microtex::Font>&) override {}
    float getFontSize() const override { return 1; }
    void setFontSize(float) override {}
    void translate(float dx, float dy) override {
        m_[4] += m_[0] * dx + m_[2] * dy;
        m_[5] += m_[1] * dx + m_[3] * dy;
    }
    void scale(float sx, float sy) override { m_[0] *= sx, m_[1] *= sx, m_[2] *= sy, m_[3] *= sy; }
    void rotate(float angle) override {
        double s = 0, c = 1;
        raster_sincos(static_cast<double>(angle), &s, &c);
        const float sn = static_cast<float>(s), cs = static_cast<float>(c);
        const float a = m_[0], b = m_[1], d = m_[2], e = m_[3];
        m_[0] = a * cs + d * sn, m_[1] = b * cs + e * sn;
        m_[2] = d * cs - a * sn, m_[3] = e * cs - b * sn;
    }
    void rotate(float angle, float px, float py) override {
        translate(px, py);
        rotate(angle);
        translate(-px, -py);
    }
    void reset() override {
        m_[0] = m_[3] = 1, m_[1] = m_[2] = m_[4] = m_[5] = 0;
        scale_to(1 / microtex::Env::fixedTextSize());
    }
    float sx() const override { return m_[0]; }
    float sy() const override { return m_[3]; }
    void drawGlyph(microtex::u16, float, float) override {}  // (its glyphs are paths)

    bool beginPath(microtex::i32) override {
        path_ = RasterPath();
        return false;
    }
    void moveTo(float x, float y) override {
        const RasterPoint p = at(x, y);
        path_.move_to(p.x, p.y);
    }
    void lineTo(float x, float y) override {
        const RasterPoint p = at(x, y);
        path_.line_to(p.x, p.y);
    }
    void cubicTo(float x1, float y1, float x2, float y2, float x3, float y3) override {
        const RasterPoint a = at(x1, y1), b = at(x2, y2), c = at(x3, y3);
        path_.cubic_to(a.x, a.y, b.x, b.y, c.x, c.y);
    }
    void quadTo(float x1, float y1, float x2, float y2) override {
        const RasterPoint a = at(x1, y1), b = at(x2, y2);
        path_.quad_to(a.x, a.y, b.x, b.y);
    }
    void closePath() override { path_.close(); }
    void fillPath(microtex::i32) override { keep(std::exchange(path_, RasterPath()), 0); }

    void drawLine(float x1, float y1, float x2, float y2) override {
        // (A level one with square ends, a rule's: a box.)
        if (y1 == y2 && stroke_.cap == microtex::CAP_BUTT) return fillRect(std::min(x1, x2), y1 - stroke_.lineWidth / 2, std::abs(x2 - x1), stroke_.lineWidth);
        RasterPath p;
        const RasterPoint a = at(x1, y1), b = at(x2, y2);
        p.move_to(a.x, a.y), p.line_to(b.x, b.y);
        keep(std::move(p), stroke_.lineWidth);
    }
    void drawRect(float x, float y, float w, float h) override { keep(round(x, y, w, h, 0, 0), stroke_.lineWidth); }
    void fillRect(float x, float y, float w, float h) override {
        if (w <= 0 || h <= 0) return;
        keep(round(x, y, w, h, 0, 0), 0);
        if (m_[1] == 0 && m_[2] == 0 && !out_->pieces.empty()) {
            const RasterPoint a = at(x, y), b = at(x + w, y + h);
            MathShape::Piece& p = out_->pieces.back();
            p.rule = true;
            p.box[0] = std::min(a.x, b.x), p.box[1] = std::min(a.y, b.y), p.box[2] = std::abs(b.x - a.x), p.box[3] = std::abs(b.y - a.y);
        }
    }
    void drawRoundRect(float x, float y, float w, float h, float rx, float ry) override { keep(round(x, y, w, h, rx, ry), stroke_.lineWidth); }
    void fillRoundRect(float x, float y, float w, float h, float rx, float ry) override { keep(round(x, y, w, h, rx, ry), 0); }

    bool too_many() const { return too_many_; }

  private:
    void scale_to(float s) { m_[0] *= s, m_[3] *= s; }
    RasterPoint at(float x, float y) const { return {m_[0] * x + m_[2] * y + m_[4], m_[1] * x + m_[3] * y + m_[5]}; }
    RasterPath round(float x, float y, float w, float h, float rx, float ry) const {
        RasterPath p;
        rx = std::clamp(rx, 0.0f, std::abs(w) / 2), ry = std::clamp(ry, 0.0f, std::abs(h) / 2);
        constexpr float k = 0.44771526f;  // (1 minus a quarter circle's control points' distance)
        auto line = [&](float px, float py) {
            const RasterPoint q = at(px, py);
            p.line_to(q.x, q.y);
        };
        auto corner = [&](float ax, float ay, float bx, float by, float ex, float ey) {
            if (rx <= 0 || ry <= 0) return;
            const RasterPoint a = at(ax, ay), b = at(bx, by), e = at(ex, ey);
            p.cubic_to(a.x, a.y, b.x, b.y, e.x, e.y);
        };
        const RasterPoint s = at(x + rx, y);
        p.move_to(s.x, s.y);
        line(x + w - rx, y);
        corner(x + w - rx * k, y, x + w, y + ry * k, x + w, y + ry);
        line(x + w, y + h - ry);
        corner(x + w, y + h - ry * k, x + w - rx * k, y + h, x + w - rx, y + h);
        line(x + rx, y + h);
        corner(x + rx * k, y + h, x, y + h - ry * k, x, y + h - ry);
        line(x, y + ry);
        corner(x, y + ry * k, x + rx * k, y, x + rx, y);
        p.close();
        return p;
    }
    void keep(RasterPath path, float line) {
        if (path.empty() || microtex::isTransparent(colour_)) return;
        if (out_->pieces.size() >= kMostPieces) {
            too_many_ = true;
            return;
        }
        MathShape::Piece p;
        p.path = std::move(path);
        p.stroke = line * std::sqrt(std::abs(m_[0] * m_[3] - m_[1] * m_[2]));
        p.own_colour = colour_ != kInk;
        p.rgba[0] = static_cast<float>(microtex::color_r(colour_)) / 255, p.rgba[1] = static_cast<float>(microtex::color_g(colour_)) / 255;
        p.rgba[2] = static_cast<float>(microtex::color_b(colour_)) / 255, p.rgba[3] = static_cast<float>(microtex::color_a(colour_)) / 255;
        out_->pieces.push_back(std::move(p));
    }

    MathShape* out_;
    microtex::color colour_ = kInk;
    microtex::Stroke stroke_;
    std::vector<float> dash_;
    RasterPath path_;
    float m_[6] = {1, 0, 0, 1, 0, 0};
    bool too_many_ = false;
};

// Text in characters the font has not, which MicroTeX hands to its
// platform: none here, so that such a formula is drawn as text.
class NoText final : public microtex::PlatformFactory {
  public:
    microtex::sptr<microtex::Font> createFont(const std::string&) override { return nullptr; }
    microtex::sptr<microtex::TextLayout> createTextLayout(const std::string& src, microtex::FontStyle, float) override {
        throw microtex::ex_invalid_param("no letters for \"" + src + "\"");
    }
};

// MicroTeX's messages as blit's are: in one line, without what each caller
// adds, the commonest in plainer words.
std::string mistake(const char* what) {
    std::string s = what;
    if (const size_t by = s.rfind("caused by: "); by != std::string::npos) s = s.substr(by + 11);
    std::ranges::replace(s, '\n', ' ');
    constexpr std::string_view command = "Unknown symbol or command or predefined Formula: '", environment = "Unknown environment: ";
    if (s.starts_with(command) && s.ends_with('\'')) return "\\" + s.substr(command.size(), s.size() - command.size() - 1) + " is not a command blit knows";
    if (s.starts_with(environment)) return "no environment is named " + s.substr(environment.size());
    if (s.starts_with("end of data")) return "something is missing at its end";
    while (s.ends_with('!') || s.ends_with('.')) s.pop_back();
    if (s.size() > 1 && std::isupper(static_cast<u8>(s[0])) && std::islower(static_cast<u8>(s[1]))) s[0] = static_cast<char>(std::tolower(static_cast<u8>(s[0])));
    return s.empty() ? "it cannot be drawn" : s;
}

}  // namespace

bool math_shape(std::string_view tex, bool display, MathShape* out, std::string* why) {
    *out = {};
    std::string said;
    if (!math_tidy(tex, &said, why)) return false;
    static std::mutex mu;
    const std::lock_guard l(mu);
    try {
        if (!microtex::MicroTeX::isInited()) {
            if (sizeof kFont < 16) return *why = "no math font in this build", false;
            microtex::PlatformFactory::registerFactory("blit", std::make_unique<NoText>());
            microtex::PlatformFactory::activate("blit");
            microtex::MicroTeX::init(microtex::FontSrcData(sizeof kFont, kFont));
        }
        microtex::Formula formula(said);
        const auto fonts = microtex::sptrOf<microtex::FontContext>();
        fonts->selectMathFont(microtex::MicroTeX::mathFontNames().front());
        fonts->selectMainFont("");
        microtex::Env env(display ? microtex::TexStyle::display : microtex::TexStyle::text, fonts, 1);
        const microtex::sptr<microtex::Box> box = formula.createBox(env);
        const float em = microtex::Env::fixedTextSize();
        out->width = box->_width / em, out->ascent = box->_height / em, out->descent = box->_depth / em;
        if (!(out->width >= 0 && out->width <= kMostEms && std::abs(out->ascent) <= kMostEms && std::abs(out->descent) <= kMostEms))
            return *out = {}, *why = "too large to draw", false;
        Keeper g(out);
        box->draw(g, 0, 0);
        if (g.too_many()) return *out = {}, *why = "too large to draw", false;
    } catch (const std::exception& e) {
        *out = {};
        *why = mistake(e.what());
        return false;
    }
    return true;
}

void math_paint(const MathShape& shape, float em, float x, float y, const float ink[3], RasterImage* img) {
    for (const MathShape::Piece& p : shape.pieces) {
        const float rgba[4] = {p.own_colour ? p.rgba[0] : ink[0], p.own_colour ? p.rgba[1] : ink[1], p.own_colour ? p.rgba[2] : ink[2], p.own_colour ? p.rgba[3] : 1};
        if (p.rule && std::min(p.box[2], p.box[3]) * em < 4) {  // (a thin bar on whole pixels: not two grey rows)
            float side[4] = {x + p.box[0] * em, y + p.box[1] * em, p.box[2] * em, p.box[3] * em};
            const int thin = p.box[2] < p.box[3] ? 0 : 1;
            const float wide = std::max(1.0f, std::round(side[thin + 2]));
            side[thin] = std::round(side[thin] + (side[thin + 2] - wide) / 2), side[thin + 2] = wide;
            RasterPath bar;
            bar.rect(side[0], side[1], side[2], side[3]);
            img->fill(raster_flatten(bar, 1, 0, 0), rgba);
            continue;
        }
        const RasterLines lines = raster_flatten(p.path, em, x, y);
        if (p.stroke > 0) {
            RasterStroke s;
            s.width = std::max(1.0f, p.stroke * em);
            s.cap = RasterStroke::kRound;
            img->fill(raster_stroke(lines, s), rgba);
        } else {
            img->fill(lines, rgba);
        }
    }
}

bool math_picture(std::string_view tex, bool display, const MathLook& look, MathPicture* out, std::string* why) {
    *out = {};
    MathShape shape;
    if (!math_shape(tex, display, &shape, why)) return false;
    const float cw = static_cast<float>(std::max(1, look.cell_w)), ch = static_cast<float>(std::max(1, look.cell_h));
    // As large as the text beside it: a text font's letters are smaller, for
    // its size, than a code font's.
    float em = look.em * 1.12f;
    if (const float room = static_cast<float>(look.room) * cw; look.room && shape.width * em > room) {
        if (shape.width * em > 2 * room) return *why = "too wide to draw here", false;
        em = room / shape.width;
    }
    const float wide = shape.width * em, up = std::max(0.0f, shape.ascent * em), down = std::max(0.0f, shape.descent * em);
    if (wide < 1 || up + down < 1) return *why = "nothing to draw", false;
    // (Room round it for what leans out of its box: an f, a hat.)
    const int margin = static_cast<int>(std::ceil(em / 4)), top = static_cast<int>(std::ceil(up)), bottom = static_cast<int>(std::ceil(down));
    const int w = static_cast<int>(std::ceil(wide)) + 2 * margin, h = top + bottom + 2 * margin;
    if (w > 4096 || h > 4096) return *why = "too large to draw", false;
    out->cols = std::max(1u, static_cast<u32>(std::ceil(wide / cw - 0.05f)));
    if (look.room) out->cols = std::min(out->cols, look.room);
    out->dx = static_cast<int>(std::lround((static_cast<float>(out->cols) * cw - wide) / 2)) - margin;
    // A little of it may be in the space between the lines.
    const float over = ch / 6;
    if (display) {
        out->rows = std::max(1u, static_cast<u32>(std::ceil((up + down - 2 * over) / ch)));
        out->dy = (static_cast<int>(out->rows) * look.cell_h - top - bottom) / 2 - margin;
    } else {
        const float base = static_cast<float>(look.baseline);
        auto more = [&](float past) { return past > over ? static_cast<u32>(std::ceil((past - over) / ch)) : 0; };
        out->text_row = more(up - base);
        out->rows = out->text_row + 1 + more(down - (ch - base));
        out->dy = static_cast<int>(out->text_row) * look.cell_h + look.baseline - top - margin;
    }
    RasterImage img(w, h);
    math_paint(shape, em, static_cast<float>(margin), static_cast<float>(margin + top), look.ink, &img);
    out->w = w, out->h = h;
    out->rgba = std::move(img.pixels());
    return true;
}

}  // namespace blit

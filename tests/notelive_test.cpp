// A note's lines drawn where they are edited (src/editor/notelive.hpp):
// what each shows and in what colour, the column of the text each character
// stands for, the rows it takes, what is drawn as one thing in place of its
// lines, and which lines are drawn again after an edit.
#include <chrono>
#include <cstdio>
#include <string>

#include "notelive.hpp"
#include "slowdown.hpp"
#include "utf8.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// A formula as a picture two columns wide, "\frac" one three rows tall.
static const MdMathFn kMath = [](std::string_view tex, bool, u32, u8, MdPic* out) {
    if (tex == "bad") return false;
    out->cols = 2, out->rows = tex.starts_with("\\frac") ? 3 : 1, out->text_row = out->rows / 2;
    out->src = tex;
    return true;
};

static std::string rows(const std::string& s, u64 line, u32 width = 80, bool math = false) {
    LiveNote n;
    n.set(s);
    std::vector<LiveRow> rows;
    LiveLook look;
    look.width = width;
    if (math) look.math = &kMath;
    if (const LiveBlock* b = n.block(line)) return "block " + std::to_string(b->first) + "-" + std::to_string(b->end) + (b->indent ? "+" + std::to_string(b->indent) : "") + " " + b->text;
    if (!n.show(line, look, &rows)) return "as written";
    std::string out;
    for (const LiveRow& r : rows) {
        if (&r != &rows[0]) out += r.start == LiveRow::kNoText ? "\n-:" : "\n" + std::to_string(r.start) + ":";
        for (const LiveRun& run : r.runs) out += run.text;
        for (const MdPic& p : r.pics) out += "{" + p.src + "@" + std::to_string(p.col) + "/" + std::to_string(p.part) + "}";
    }
    return out;
}
// Its first row's runs with their look: ink, style, tone, link.
static std::string looks(const std::string& s, u64 line) {
    LiveNote n;
    n.set(s);
    std::vector<LiveRow> rows;
    if (!n.show(line, {}, &rows)) return "as written";
    std::string out;
    for (const LiveRun& r : rows[0].runs)
        if (r.text.find_first_not_of(' ') != std::string::npos)
            out += "[" + r.text + "|" + std::to_string(r.ink) + (r.style ? " s" + std::to_string(r.style) : "") + (r.tone ? " t" + std::to_string(r.tone) : "") + (r.link.empty() ? "" : " " + r.link) + "]";
    return out;
}
// The text its characters stand for: each run's columns as [first-last].
static std::string places(const std::string& s, u64 line) {
    LiveNote n;
    n.set(s);
    std::vector<LiveRow> rows;
    if (!n.show(line, {}, &rows)) return "as written";
    std::string out;
    for (const LiveRow& r : rows)
        for (const LiveRun& run : r.runs) out += run.cols[0] == ~0u ? "[-]" : "[" + run.text + "=" + std::to_string(run.cols.front()) + "-" + std::to_string(run.cols.back()) + "]";
    return out;
}

static void test_text() {
    check("a heading", looks("# A *b*", 0), "[A |1 s1][b|1 s3]");
    check("a heading's places", places("## A  ##", 0), "[A=3-3]");
    check("an underlined one", looks("A\nB\n===", 1), "[B|1 s1]");
    check("and its line", rows("A\n===", 1), "");
    check("no heading", looks("#tag and #a/b.", 0), "[#tag|9][ and |0][#a/b|9][.|0]");
    check("emphasis", places("a **b _c_** ~~d~~", 0), "[a =0-1][b =4-5][c=7-7][ =11-11][d=14-14]");
    check("over two lines", looks("a **b\nc** d", 0) + looks("a **b\nc** d", 1), "[a |0][b|0 s1][c|0 s1][ d|0]");
    check("code", looks("a `b c` d", 0), "[a |0][b c|5 t1][ d|0]");
    check("code's places", places("a `` b` `` d", 0), "[a =0-1][b`=5-6][ d=10-11]");
    check("links", looks("[a *b*](x.md) https://e.org [[N#H|t]] [[M]]", 0), "[a |6 x.md][b|6 s2 x.md][https://e.org|6 https://e.org][t|6 N#H][M|6 M]");
    check("links' places", places("[ab](x.md) [[N|t]] [[M]]", 0), "[ab=1-2][ =10-10][t=15-15][ =18-18][M=21-21]");
    check("one given elsewhere", looks("[a][r]\n\n[r]: x.md", 0) + rows("[a][r]\n\n[r]: x.md", 2), "[a|6 x.md]as written");
    check("escapes and entities", places("\\*a\\* &amp; b", 0), "[*a* & b=1-12]");
    check("a tag escaped", looks("\\#a b#c", 0), "[#a b#c|0]");
    check("a comment in it", rows("a <!-- x --> b", 0), "a b");
    check("tags alone", rows("<details>", 0), "as written");
    check("a footnote", rows("a[^x] b[^y]\n\n[^y]: Y\n[^x]: X", 0) + "|" + rows("a[^x] b[^y]\n\n[^y]: Y\n[^x]: X", 2), "a\xC2\xB9 b\xC2\xB2|\xC2\xB2: Y");
    check("wide characters", places("\xE4\xBD\xA0 **\xE5\xA5\xBD** x", 0), "[\xE4\xBD\xA0 =0-2][\xE5\xA5\xBD=5-5][ x=9-10]");
    check("a rule of the front matter's, code", rows("---\na: b\n---\n    c", 0) + "|" + rows("---\na: b\n---\n    c", 3), "as written|as written");
}

// The front matter's lines: a property's name to click, a yes or no with its box.
static void test_properties() {
    const std::string note = "---\nstatus: to read\nread: yes\nlate:  no\nafter: [[Groups]]\nlist:\n  - a\n# why\nwide: " + std::string(100, 'x') + "\n---\n";
    check("a value", looks(note, 1), "[status|" + std::to_string(kMdMuted) + " prop:][: |" + std::to_string(kMdMuted) + "][to read|0]");
    check("a yes, a no", rows(note, 2) + "|" + rows(note, 3), "read: \xE2\x8A\xA0 yes|late:  \xE2\x96\xA1 no");
    check("their places", places(note, 3), "[late=0-3][:  =4-6][\xE2\x96\xA1=7-7][-][no=7-8]");
    check("a link, a name alone", rows(note, 4) + "|" + rows(note, 5), "after: [[Groups]]|list:");
    check("as they are written", rows(note, 6) + "|" + rows(note, 7) + "|" + rows(note, 8), "as written|as written|as written");
}

static void test_front() {
    check("a list", rows("- a\n  * b\n    + c", 0) + "|" + rows("- a\n  * b\n    + c", 1) + "|" + rows("- a\n  * b\n    + c", 2), "\xE2\x80\xA2 a|  \xE2\x97\xA6 b|    \xE2\x96\xAA c");
    check("numbers", looks("12. a", 0), "[12.|9][a|0]");
    check("tasks", rows("- [ ] a", 0) + "|" + looks("- [x] b\n  c", 0) + "|" + looks("- [x] b\n  c", 1), "\xE2\x80\xA2 \xE2\x96\xA1 a|[\xE2\x80\xA2|9][\xE2\x8A\xA0|9][b|8]|[c|8]");
    check("a task's places", places("- [ ] a", 0), "[\xE2\x80\xA2=0-0][ =1-1][\xE2\x96\xA1=2-2][ =4-4][a=6-6]");
    check("a quote", looks("> a", 0) + rows("> a\n>\n> b", 1), "[\xE2\x96\x8E|9][a|7]\xE2\x96\x8E");
    check("a callout", looks("> [!tip]- T *i*\n> c", 0) + looks("> [!tip]- T *i*\n> c", 1), "[\xE2\x96\x8C|26][T |26 s1][i|26 s3][\xE2\x96\x8C|26][c|0]");
    check("one with no title", looks("> [!warning]", 0) + looks("> [!proof]", 0), "[\xE2\x96\x8C|27][Warning|27 s1][\xE2\x96\x8C|28][Proof|28 s1]");
    check("a rule", rows("a\n\n---", 2), "");
    check("a fence", rows("```py x\na\n```", 0) + "|" + rows("```py x\na\n```", 1) + "|" + rows("```py x\na\n```", 2), "py x|as written|");
}

static void test_rows() {
    check("two rows", rows("one two **three** four", 0, 12), "one two \n10:three four");
    check("a list's go on under it", rows("- one two three", 0, 10), "\xE2\x80\xA2 one two \n10:  three");
    check("a quote's bar", rows("> one two three", 0, 10), "\xE2\x96\x8E one two \n10:\xE2\x96\x8E three");
    check("a word too long", rows("abcdefghijklm no", 0, 8), "abcdefgh\n8:ijklm no");
    check("math", rows("a $x$ b", 0, 80, true), "a    b{x@2/0}");
    check("not drawn yet", rows("a $\\alpha$ b $bad$", 0, 80, false), "a \xCE\xB1 b bad");
    check("tall math", rows("- a $\\frac12$ b", 0, 80, true), "  {\\frac12@4/0}\n0:\xE2\x80\xA2 a    b{\\frac12@4/1}\n-:  {\\frac12@4/2}");
    check("tall math on the second row", rows("one two $\\frac12$ x", 0, 8, true), "one two \n8:{\\frac12@0/0}\n8:   x{\\frac12@0/1}\n-:{\\frac12@0/2}");
}

static void test_blocks() {
    check("a table", rows("a | b\n--|--\n1 | 2\ntext", 0), "block 0-3 a | b\n--|--\n1 | 2\n");
    check("its end", rows("a | b\n--|--\n1 | 2\ntext", 3), "text");
    check("no table", rows("a | b\nc | d", 0), "a | b");
    check("in a quote, with an address", rows("> | [a][r] | b |\n> |---|---|\n\n[r]: x.md", 1), "block 0-2 > | [a][r] | b |\n> |---|---|\n\n[r]: x.md\n");
    check("math on its own", rows("a\n\n  $$\n  x\n  $$", 3), "block 2-5+2 $$\nx\n$$\n");
    check("a diagram", rows("```mermaid\ngraph LR\na-->b\n```", 2), "block 0-4 ```mermaid\ngraph LR\na-->b\n```\n");
    const std::string result = "a\n```result\nbuild: ~/lab\n```\n";
    check("a live result, in a file that has none", rows(result, 2), "as written");
    LiveNote n;
    n.set(result);
    n.set(result, true);
    const LiveBlock* const b = n.block(2);
    check("in a note", b ? std::to_string(b->first) + "-" + std::to_string(b->end) + " " + b->text : "none", "1-4 ```result\nbuild: ~/lab\n```\n");
    check("its lines to be drawn anew", std::to_string(n.changed(2) == n.gen()) + std::to_string(n.changed(0) == n.gen()), "10");
    check("a picture", rows("- ![a](b.png)", 0) + rows("x ![[b.png|40]]", 0), "block 0-1 - ![a](b.png)\nblock 0-1 x ![[b.png|40]]\n");
    check("no picture", rows("`![a](b.png)`", 0), "![a](b.png)");
}

// The lines stamped anew after an edit.
static std::string again(const std::string& a, const std::string& b) {
    LiveNote n;
    n.set(a);
    n.set(b);
    std::string out;
    for (u64 k = 0; k < n.lines(); ++k)
        if (n.changed(k) == n.gen()) out += (out.empty() ? "" : " ") + std::to_string(k);
    return out;
}
static void test_again() {
    check("one line", again("a\n\nb\n\nc", "a\n\nbx\n\nc"), "2");
    check("nothing", again("a", "a"), "0");
    check("its paragraph", again("a\nb\nc\n\nd", "a\nbx\nc\n\nd"), "0 1 2");
    check("lines more", again("a\n\nb\n\nc", "a\n\nb\n\nx\n\nc"), "4 5");
    check("code opened over the rest", again("a\n\nb\n\nc", "a\n```\nb\n\nc"), "1 2 3 4");
    check("a table's row", again("| a |\n|---|\n| b |\n\nx", "| a |\n|---|\n| c |\n\nx"), "0 1 2");
    check("an address", again("[a][r]\n\nb\n\n[r]: x", "[a][r]\n\nb\n\n[r]: y"), "0 1 2 3 4");
    check("both ends", again("a\n\nb\n\nc", "ax\n\nb\n\ncx"), "0 4");
}

// 5,000 lines of a note read again at each key, and drawn all of them.
static void test_long() {
    std::string s;
    for (int k = 0; k < 625; ++k)
        s += "## Part " + std::to_string(k) + "\n\nSome *text* with [a link](page.md), `code` and $x_" + std::to_string(k) + "$, a line of an ordinary length.\nIt goes on **here** [[Note " + std::to_string(k) + "]] #tag.\n\n- [ ] a task\n- an item with #tag in it\n\n";
    LiveNote n;
    n.set(s);
    const auto t0 = std::chrono::steady_clock::now();
    const int kTimes = 20;
    for (int k = 0; k < kTimes; ++k) s.insert(s.size() / 2, "x"), n.set(s);
    const auto t1 = std::chrono::steady_clock::now();
    std::vector<LiveRow> rows;
    size_t all = 0;
    for (u64 k = 0; k < n.lines(); ++k) all += n.show(k, {}, &rows) ? rows.size() : 1;
    const auto t2 = std::chrono::steady_clock::now();
    const auto ms = [](auto d) { return std::chrono::duration<double, std::milli>(d).count(); };
    std::printf("%zu lines: read again in %.2f ms, all drawn in %.2f ms\n", n.lines(), ms(t1 - t0) / kTimes, ms(t2 - t1));
    check("all drawn", all >= n.lines() ? "yes" : "no", "yes");
    // Made to be slow.
    for (const char* bad : {"[[", "![[", "[^", "**a ", "`", "$", "<b>", "> ", "- ", "| a |\n|---|\n", "[a]: b\n[a]\n"}) {
        std::string t;
        while (t.size() < 60000) t += bad;
        const auto a = std::chrono::steady_clock::now();
        n.set(t);
        for (u64 k = 0; k < n.lines(); ++k) n.show(k, {}, &rows);
        if (const double took = ms(std::chrono::steady_clock::now() - a); took > 5000 * kSlowdown) check(std::string("slow: ") + bad, std::to_string(took) + " ms", "less");
    }
}

int main() {
    test_text();
    test_properties();
    test_front();
    test_rows();
    test_blocks();
    test_again();
    test_long();
    if (failed == 0) std::printf("notelive ok\n");
    return failed ? 1 : 0;
}

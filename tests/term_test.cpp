// The terminal's screen (term.hpp), fed what programs write: tab stops,
// what is written again (CSI b), colours and links, pictures cut off part
// way, a prompt's place when its line wraps, and more links than there are
// numbers for. (With a shell, and what a tab does: tests/drive/term.py.)
#include "term.hpp"

#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>

#include "utf8.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%s]\n    got      [%s]\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, u64 got, u64 want) { check(what, std::to_string(got), std::to_string(want)); }

// Row 0 once `bytes` are written on a screen of 24 columns.
static std::string row(std::string_view bytes) {
    Term t(24, 4);
    t.feed(bytes);
    return t.row_text(0);
}

static std::string link_to(const std::string& to, const std::string& text) { return "\x1b]8;;" + to + "\x1b\\" + text + "\x1b]8;;\x1b\\"; }

static void tabs() {
    check("a tab", row("a\tb"), "a       b");
    check("two stops on (CSI 2 I)", row("a\x1b[2Ib"), "a               b");
    check("no further than the row", row("a\x1b[99Ib"), "a                      b");
    check("a stop back (CSI Z)", row("a\tbc\x1b[Zd"), "a       dc");
    check("from a stop, to the one before it", row("0123456789\r\t\x1b[ZX"), "X123456789");
    check("two back", row("0123456789abcdefghij\x1b[2ZX"), "01234567X9abcdefghij");
}

static void again() {
    check("the last character again (CSI b)", row("ab\x1b[3b"), "abbbb");
    check("wherever the cursor has gone since", row("abc\r\x1b[2b"), "ccc");
    check("one two columns wide", row("\xE6\x97\xA5\x1b[2b."), "\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5.");
    check("none written yet", row("\x1b[5bx"), "x");
    check("nor since a reset", row("a\x1b" "c\x1b[5bx"), "x");
}

// Lines lit (mark_line): their text alone, by their number, kept as they
// scroll up and as they wrap to another width.
static void marked() {
    Term t(10, 3);
    const auto lit = [&] {
        std::string out;
        for (u32 r = 0; r < t.rows(); ++r, out += '|')
            for (u32 c = 0; c < t.cols(); ++c)
                if (t.at(r, c).cp != ' ') out += static_cast<char>('0' + t.at(r, c).mark());
        return out;
    };
    t.feed("one\r\n\x1b[1mtwo\x1b[0m\r\nthree");
    t.mark_line(1, 3);
    check("its text", lit(), "000|333|00000|");
    check("and nothing after it", t.at(1, 5).mark(), 0);
    check("what it was drawn with stays", t.at(1, 0).attr & TermCell::kBold, TermCell::kBold);
    t.feed("\r\nfour");
    check("scrolled up a line", lit(), "333|00000|0000|");
    t.mark_line(0, 2);
    t.mark_line(99, 2);
    t.resize(4, 4);
    const auto all = [&] {  // (the scrollback and the screen: a digit for each row's first cell)
        std::string out;
        for (size_t i = 0; i < t.history(); ++i) out += static_cast<char>('0' + t.history_line(i)[0].mark());
        for (u32 r = 0; r < t.rows(); ++r) out += static_cast<char>('0' + t.at(r, 0).mark());
        return out;
    };
    check("wrapped anew, the scrollback's too", all().substr(0, 5), "23000");
    t.mark_line(1, 0);
    check("lit no more", all().substr(0, 5), "20000");
}

static void colours() {
    Term t(24, 4);
    t.feed("\x1b[58;2;1;4;7mA\x1b[0m\x1b[58;5;9mB\x1b[0;58:2::1:4:7mC\x1b[0;58;5;1;31mD");
    for (u32 c = 0; c < 4; ++c) check("an underline's colour is no attribute", t.at(0, c).attr, 0);
    check("and what comes after it is read", t.at(0, 3).fg, kTermIndexed | 1);

    Term l(24, 4);
    l.feed("\x1b]8;;http://a.test\x1b\\\x1b[31ma\x1b[0mb\x1b[mc\x1b]8;;\x1b\\d");
    check("a link, coloured", l.link(l.at(0, 0).link), "http://a.test");
    check("goes on past SGR 0", l.link(l.at(0, 1).link), "http://a.test");
    check("and past an SGR of nothing", l.link(l.at(0, 2).link), "http://a.test");
    check("whose colours are gone", l.at(0, 1).fg, kTermDefault);
    check("until it is ended", l.at(0, 3).link, 0);
}

// (Pictures of one pixel: three bytes, red, green and blue, in base64.)
static void pictures() {
    Term t(24, 4);
    t.feed("\x1b_Ga=T,f=24,s=9,v=9,m=1;AAAA\x1b\\");
    check("a picture in parts is not there yet", t.pictures().size(), 0);
    t.feed("\x1b_Ga=T,f=24,s=1,v=1;/wAA\x1b\\");
    check("another, whole, while it was under way", t.pictures().size(), 1);
    if (!t.pictures().empty()) check("is itself, not the end of the first", t.pictures()[0].w, 1);
    Term p(24, 4);
    p.feed("\x1b_Ga=T,f=24,s=1,v=1,m=1;/w\x1b\\\x1b_Gm=0;AA\x1b\\");
    check("one in parts is joined", p.pictures().size(), 1);
}

static void prompts() {
    const std::string prompt = "\x1b]133;A\a" + std::string(30, 'p') + "$ \x1b]133;B\a";
    Term t(40, 6);
    t.feed(prompt);
    check("at an empty prompt", t.at_empty_prompt(), true);
    for (const u32 cols : {20u, 25u, 11u, 60u, 31u, 40u}) {
        t.resize(cols, 6);
        check(("and still, " + std::to_string(cols) + " columns wide").c_str(), t.at_empty_prompt(), true);
    }
}

// More links on show and in the history than there are numbers: the oldest
// become plain text, many at a time, so that not each new one is a look at
// every cell there is.
static void links() {
    Term t(80, 24, 100000);
    constexpr int kMany = 90000;
    std::string s;
    for (int i = 0; i < kMany; ++i) s += link_to("http://a.test/" + std::to_string(i), "x") + "\r\n";
    const auto start = std::chrono::steady_clock::now();
    t.feed(s);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    auto to = [&](size_t line) { return t.link(t.history_line(line)[0].link); };
    check("every line kept", t.history(), static_cast<u64>(kMany + 1 - 24));
    check("the oldest link, plain text by now", to(0), "");
    check("a late one, itself", to(kMany - 100), "http://a.test/" + std::to_string(kMany - 100));
    size_t wrong = 0, held = 0;
    for (size_t i = 0; i < t.history(); ++i) {
        const std::string l = to(i);
        held += !l.empty();
        wrong += !l.empty() && l != "http://a.test/" + std::to_string(i);
    }
    check("none goes where another did", wrong, 0);
    check("nearly as many as there are numbers", held > 60000, true);
    if (took > 20) check("in a moment", std::to_string(took) + " s", "under 20 s");
}

static void cuts() {
    const std::string s = "a\xC3\xA9\xE6\x97\xA5z";
    check("the end of a text", std::string(utf8_tail(s, 1)), "z");
    check("in characters, not bytes", std::string(utf8_tail(s, 2)), "\xE6\x97\xA5z");
    check("and whole ones", std::string(utf8_tail(s, 3)), "\xC3\xA9\xE6\x97\xA5z");
    check("all of it", std::string(utf8_tail(s, 99)), s);
}

int main() {
    tabs();
    again();
    colours();
    marked();
    pictures();
    prompts();
    links();
    cuts();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
}

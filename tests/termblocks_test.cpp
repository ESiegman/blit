// A terminal's commands as blocks (termblocks.hpp): what a shell's marks say
// of each command (term.hpp: when it ran, its line), its output and its line
// as text, which rows a fold or a filter leaves out, and that it leaves
// nothing out of what is kept.
#include <unistd.h>

#include <cstdio>
#include <string>
#include <string_view>

#include "term.hpp"
#include "termblocks.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%s]\n    got      [%s]\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, u64 got, u64 want) { check(what, std::to_string(got), std::to_string(want)); }

static std::string lines(int from, int to, const char* word = "line") {
    std::string s;
    for (int i = from; i <= to; ++i) s += word + std::string(" ") + std::to_string(i) + "\r\n";
    return s;
}
static std::string ran(const std::string& line, const std::string& out, int exit = 0, const char* said = "") {
    return "\x1b]133;A\a$ \x1b]133;B\a" + line + "\r\n\x1b]133;C" + said + "\a" + out + "\x1b]133;D;" + std::to_string(exit) + "\a";
}
static const std::string kPrompt = "\x1b]133;A\a$ \x1b]133;B\a";

// The rows shown, blank ones at the end left off, joined by "|"; and each
// place and index turned into the other and back.
static std::string shown(TermBlocks& b, const Term& t) {
    b.update(t);
    std::string out;
    size_t kept = 0;
    for (u64 p = 0; p < b.count(); ++p) {
        const u64 i = b.index(p);
        if (b.places(i) != p || b.hidden(i)) return "place " + std::to_string(p) + " is index " + std::to_string(i) + " is place " + std::to_string(b.places(i));
        const std::string row = i < t.history() ? Term::line_text(t.history_line(i).data(), static_cast<u32>(t.history_line(i).size())) : t.row_text(static_cast<u32>(i - t.history()));
        out += (p ? "|" : "") + row;
        if (!row.empty()) kept = out.size();
    }
    out.resize(kept);
    return out;
}
static std::string output(const Term& t, size_t command) {
    u64 a = 0, b = 0;
    bool cut = false;
    if (!term_output_rows(t, command, &a, &b, &cut)) return "(none)";
    return (cut ? "(cut)" : "") + term_lines_text(t, a, b);
}
static std::shared_ptr<const TermFilter> filter(const std::string& s) {
    std::string why;
    std::shared_ptr<const TermFilter> f = TermFilter::make(s, &why);
    if (!f) std::printf("FAIL: the filter %s: %s\n", s.c_str(), why.c_str()), ++failed;
    return f;
}

static void words() {
    check("less than a millisecond", term_took_text(400'000), "<1 ms");
    check("milliseconds", term_took_text(340'900'000), "341 ms");
    check("seconds", term_took_text(1'449'000'000), "1.45 s");
    check("nearly a minute", term_took_text(59'949'000'000), "59.9 s");
    check("a minute, not 60.0 s", term_took_text(59'960'000'000), "1 min");
    check("minutes", term_took_text(200'000'000'000), "3 min 20 s");
    check("hours", term_took_text(7'500'000'000'000), "2 h 5 min");
    check("a count", term_count_text(1234567), "1,234,567");
    check("a small one", term_count_text(999), "999");
    check("a text cut by characters", text_cut("h\xC3\xA9llo", 2), "h\xC3\xA9\xE2\x80\xA6");
    check("one that fits", text_cut("h\xC3\xA9", 2), "h\xC3\xA9");
}

static void marks() {
    Term t(20, 6);
    t.feed("\x1b]133;A\a$ \x1b]133;B\asleep\r\n\x1b]133;C\a");
    ::usleep(20'000);
    check("nothing said while it runs", t.commands().back().took_ns(), 0);
    t.feed("\x1b]133;D;0\a");
    check("how long it took, from C to D", t.commands().back().took_ns() >= 20'000'000 ? "20 ms or more" : "less", "20 ms or more");
    check("its line, off the screen", term_command_line(t, t.commands().back()), "sleep");
    t.feed(ran("make -j8 all; make test", "", 0));
    check("a line the width wrapped, whole", term_command_line(t, t.commands().back()), "make -j8 all; make test");
    t.feed(ran("ls      12:30", "a\r\n", 0, ";cmdline_url=ls%20%3B%25%0Ax"));
    check("as the shell says it, over what is on the screen", term_command_line(t, t.commands().back()), "ls ;%\nx");
    check("each command has a number of its own", t.commands()[1].id - t.commands()[0].id, 1);
    t.feed("\x1b]133;A\a$ \x1b]133;B\ax\r\n\x1b]133;C;aid=3;cmdline_url=x%2\a");
    check("among others, an escape cut short as it is", term_command_line(t, t.commands().back()), "x%2");
}

static void folding() {
    Term t(20, 6);
    t.feed(ran("one", lines(1, 3)) + ran("two", lines(1, 12)) + kPrompt);
    check("the output, as text", output(t, 0), "line 1\nline 2\nline 3\n");
    TermBlocks b;
    const u64 one = t.commands()[0].id, two = t.commands()[1].id;
    const std::string all = shown(b, t);
    b.fold(two);
    check("the long one folded: its prompt stays", shown(b, t), "$ one|line 1|line 2|line 3|$ two|$");
    check("how many lines it has", b.find(two)->lines, 12);
    check("what is kept is kept", output(t, 1), [] { std::string s; for (int i = 1; i <= 12; ++i) s += "line " + std::to_string(i) + "\n"; return s; }());
    b.fold(one);
    check("both", shown(b, t), "$ one|$ two|$");
    check("a row in it is of its fold", b.hider(2), one);
    check("the prompt is of none", b.hider(4), 0);
    b.open(one);
    check("the first shown again", shown(b, t), "$ one|line 1|line 2|line 3|$ two|$");
    t.feed("new\r\n\x1b]133;C\athree\r\n");
    check("what comes after is shown", shown(b, t), "$ one|line 1|line 2|line 3|$ two|$ new|three");
    b.fold(two, filter("1"));
    check("filtered: the lines with it", shown(b, t), "$ one|line 1|line 2|line 3|$ two|line 1|line 10|line 11|line 12|$ new|three");
    check("how many of how many", term_count_text(b.find(two)->kept) + " of " + term_count_text(b.find(two)->lines), "4 of 12");
    b.fold(two, filter("nothing has this"));
    check("none has it", shown(b, t), "$ one|line 1|line 2|line 3|$ two|$ new|three");
    b.fold(two, filter("/\\v(3|7)$/"));
    check("a pattern", shown(b, t), "$ one|line 1|line 2|line 3|$ two|line 3|line 7|$ new|three");
    b.open_all();
    check("all shown again", shown(b, t), all + " new|three");
    std::string why;
    check("a pattern that is not one is refused, and why", TermFilter::make("/(/", &why) ? "taken" : why.empty() ? "no reason" : "refused", "refused");
    check("either case", filter("ERR")->matches("an err") && filter("err")->matches("an ERR") ? "yes" : "no", "yes");
    check("a pattern's capital makes it exact", filter("/ERR/")->matches("an err") ? "yes" : "no", "no");
    check("a slash alone is text", filter("/")->matches("a/b") ? "yes" : "no", "yes");
}

// An output that comes while it is filtered, wrapped lines, the history
// losing its oldest lines, a new width: the same as looking at it all at once.
static void running() {
    Term t(10, 5, 40);
    TermBlocks b;
    t.feed("\x1b]133;A\a$ \x1b]133;B\arun\r\n\x1b]133;C\a");
    b.fold(t.commands().back().id, filter("hit"));
    check("no output yet", shown(b, t), "$ run");
    std::string want = "$ run";
    for (int i = 1; i <= 12; ++i) {
        t.feed("miss " + std::to_string(i) + "\r\n");
        if (i % 4 == 0) t.feed("a longer line hit " + std::to_string(i) + "\r\n");
        if (i % 4 == 0) want += "|a longer l|ine hit " + std::to_string(i);
        check("as it comes", shown(b, t), want);
    }
    check("a wrapped line is one", b.find(t.commands().back().id)->lines, 15);
    t.feed("not ended");
    check("the cursor's line is shown", shown(b, t), want + "|not ended");
    t.feed("\r\n\x1b]133;D;0\a" + kPrompt);
    check("until it ends", shown(b, t), want + "|$");
    t.resize(30, 5);
    check("a new width", shown(b, t), "$ run|a longer line hit 4|a longer line hit 8|a longer line hit 12|$");
    t.resize(10, 5);
    check("and back", shown(b, t), want + "|$");
    const u64 id = t.commands().front().id;
    t.feed("\r\n" + lines(1, 30, "x"));
    check("its prompt gone from the history: its output's first row kept", t.commands().front().id == id && t.lines_gone() > t.commands().front().output && b.find(id) ? "still there" : "gone", "still there");
    const std::string now = shown(b, t);
    TermBlocks fresh;
    fresh.fold(id, filter("hit"));
    check("the same as looked at afresh", now, shown(fresh, t));
    t.feed(lines(1, 60, "y"));
    b.update(t);
    check("a command gone takes its fold with it", b.any() ? "kept" : "gone", "gone");
}

static void screens() {
    Term t(20, 6);
    t.feed(ran("one", lines(1, 3)) + kPrompt);
    TermBlocks b;
    b.fold(t.commands()[0].id);
    check("folded", shown(b, t), "$ one|$");
    t.feed("\x1b[?1049h\x1b[Hfull");
    check("a full-screen program's screen is its own", shown(b, t), "full");
    t.feed("\x1b[?1049l");
    check("and after it, as before", shown(b, t), "$ one|$");
    t.feed("\x1b[2;1H");
    check("the cursor put back into it is seen", shown(b, t).find("line 1") != std::string::npos ? "seen" : "hidden", "seen");
    Term bare(20, 6);
    bare.feed(lines(1, 3));
    TermBlocks none;
    check("no marks: every row", shown(none, bare), "line 1|line 2|line 3");
    check("as many as there are", none.count(), 6);
    // An output that does not end its last line: the prompt after it is on that row, which is shown.
    Term tail(20, 6);
    tail.feed(ran("p", "a\r\nb") + kPrompt);
    TermBlocks e;
    e.fold(tail.commands()[0].id);
    check("a last line with no end stays with the prompt", shown(e, tail), "$ p|b$");
}

// A piece of the rows as it is copied: a line the width wrapped is one.
static void parts() {
    Term t(10, 5, 100);
    t.feed("make -j8 all test\r\nok\r\n");
    check("a wrapped line, copied whole", term_part_text(t, 0, 0, 2, 2), "make -j8 all test\nok");
    check("part of it, over the wrap", term_part_text(t, 0, 5, 1, 4), "-j8 all t");
    check("one row", term_part_text(t, 2, 0, 2, 1), "o");
}

int main() {
    parts();
    words();
    marks();
    folding();
    running();
    screens();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}

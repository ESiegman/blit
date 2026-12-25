// Bookmarks (bookmarks.hpp): a line found again in a text something else
// changed (moved, changed in its place, one of several that say the same,
// gone), a place followed through edits (its line taken out and put back),
// the rows they are listed in, and their table in blit's own state.db.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "blitstate.hpp"
#include "bookmarks.hpp"
#include "scratch.hpp"
#include "statedb.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Where line `line` (from 1) of `was` is in `now` ("?": not sure).
static std::string found(const std::string& was, u64 line, const std::string& now) {
    const auto a = str_split(was, '\n'), b = str_split(now, '\n');
    const BookmarkFound f = bookmark_find(bookmark_lines(b), bookmark_anchor(bookmark_lines(a), line - 1), line - 1);
    return std::to_string(f.line + 1) + (f.sure ? "" : "?");
}

static void test_find() {
    const std::string code = "int a;\nint b;\nvoid f() {\n    start();\n    stop();\n}\nint c;\n";
    check("the same text", found(code, 4, code), "4");
    check("lines put in above", found(code, 4, "// one\n// two\n" + code), "6");
    check("lines taken out above", found(code, 4, code.substr(7)), "3");
    check("indented differently", found(code, 4, "int a;\nint b;\nvoid f() {\n\tstart();\n\tstop();\n}\nint c;\n"), "4");
    check("CRLF line breaks", found(code, 4, "int a;\r\nint b;\r\nvoid f() {\r\n    start();\r\n    stop();\r\n}\r\nint c;\r\n"), "4");
    check("the line changed in its place", found(code, 4, "\nint a;\nint b;\nvoid f() {\n    start(now);\n    stop();\n}\nint c;\n"), "5");
    check("moved to the end, out of its place", found(code, 4, "int a;\nint b;\nvoid f() {\n    stop();\n}\nint c;\nstart();\n"), "7");
    check("the line gone", found(code, 4, "int a;\nint b;\nvoid f() {\n    stop();\n}\nint c;\n"), "4?");
    check("another file altogether", found(code, 4, "x\ny\n"), "3?");
    check("an empty file", found(code, 4, ""), "1?");

    // (Lines that say little are told by what is around them.)
    const std::string twice = "f:\n{\n  a\n}\ng:\n{\n  b\n}\nh:\n{\n  c\n}\n";
    check("the second of three braces, after lines put in above it", found(twice, 6, "f:\n{\n  a\n  a2\n  a3\n  a4\n}\ng:\n{\n  b\n}\nh:\n{\n  c\n}\n"), "9");
    check("the first gone", found(twice, 6, "g:\n{\n  b\n}\nh:\n{\n  c\n}\n"), "2");
    check("an empty line between its neighbours", found("a one\n\nb two\n\nc three\n", 4, "new\na one\n\nb two\n\nc three\n"), "5");
    check("the last line, one added after it", found("a\nb\nthe last", 3, "a\nb\nthe last\nmore"), "3");
}

// A text edited (bytes `from` to `to` for `with`), a place in it told.
struct Edited {
    std::string text;
    BookmarkPlace at;
    std::string says;
    Edited(std::string t, u64 line) : text(std::move(t)) {
        const auto l = str_split(text, '\n');
        says = bookmark_trim(l[line - 1]);
        at.at = static_cast<u64>(l[line - 1].data() - text.data()) + std::min(l[line - 1].find_first_not_of(" \t"), l[line - 1].size());
    }
    u64 start_of(u64 p) const { return p ? text.rfind('\n', p - 1) + 1 : 0; }  // (npos + 1: 0)
    u64 end_of(u64 p) const { return static_cast<u64>(std::min(text.find('\n', p), text.size())); }
    Edited& edit(const std::string& take, const std::string& with, size_t after = 0) {
        const u64 from = text.find(take, after), to = from + take.size(), ls = start_of(at.at), le = end_of(at.at);
        bookmark_before(&at, from, take.size(), ls, le, std::min(static_cast<u64>(text.find_first_not_of(" \t", ls)), le));
        text.replace(from, take.size(), with);
        const u64 end = from + with.size(), put_at = start_of(from);
        bookmark_after(&at, from, to, end, std::string_view(text).substr(put_at, end_of(end) - put_at), put_at, says);
        return *this;
    }
    std::string shown() const { return (at.lost ? "lost " : "") + bookmark_trim(std::string_view(text).substr(start_of(at.at), end_of(at.at) - start_of(at.at))); }
};

static void test_places() {
    const std::string t = "one\n  two\nthree\nfour\n";
    check("text put in above", Edited(t, 2).edit("one\n", "one\nnew\n").shown(), "two");
    check("the line split before it", Edited(t, 2).edit("  two", "\n  two").shown(), "two");
    check("typed at its start", Edited(t, 2).edit("two", "xtwo").shown(), "xtwo");
    check("its text changed", Edited(t, 2).edit("two", "2").shown(), "2");
    check("joined to the line above", Edited(t, 2).edit("\n  ", " ").shown(), "one two");
    check("the line above deleted", Edited(t, 2).edit("one\n", "").shown(), "two");
    check("the line deleted", Edited(t, 2).edit("  two\n", "").shown(), "lost three");
    check("deleted and put back (undo)", Edited(t, 2).edit("  two\n", "").edit("one\n", "one\n  two\n").shown(), "two");
    check("moved: cut, and pasted below", Edited(t, 2).edit("  two\n", "").edit("four\n", "four\ntwo\n").shown(), "two");
    check("all of the text formatted as one edit", Edited(t, 2).edit(t, "one\nand\n\ttwo\nthree\nfour\n").shown(), "two");
    check("all of it replaced with something else", Edited(t, 2).edit(t, "nothing of it\n").shown().substr(0, 4), "lost");
    check("the last line with no line break, deleted with the break before it", Edited("a\nb", 2).edit("\nb", "").shown(), "lost a");
}

static std::string rows(const std::vector<Bookmark>& marks, const std::string& root, bool all) {
    std::string out;
    for (const BookmarkRow& r : bookmark_rows(marks, root, all)) out += r.heading ? r.text + "(" + std::to_string(r.count) + ") " : std::to_string(marks[r.mark].line + 1) + " ";
    return out;
}

static void test_rows() {
    std::vector<Bookmark> marks(4);
    marks[0].path = "/w/p/b.c", marks[0].line = 9;
    marks[1].path = "/w/p/b.c", marks[1].line = 1;
    marks[2].path = "/w/p/a.c", marks[2].line = 4;
    marks[3].path = "/w/other/z.c";
    check("a project's, by file and line", rows(marks, "/w/p", false), "a.c(1) 5 b.c(2) 2 10 ");
    check("and the others after them", rows(marks, "/w/p", true), "a.c(1) 5 b.c(2) 2 10 /w/other/z.c(1) 1 ");
    check("a folder whose name starts the same is not in it", rows(marks, "/w/o", false), "");
}

static std::string all_of(StateDb& db) {
    std::string out;
    for (const Bookmark& b : bookmarks_read(db)) {
        out += std::to_string(b.id) + " " + b.path + ":" + std::to_string(b.line) + (b.lost ? " lost" : "") + " [" + b.note + "] " + b.anchor.text;
        for (const std::string& s : b.anchor.before) out += " <" + s;
        for (const std::string& s : b.anchor.after) out += " >" + s;
        out += "; ";
    }
    return out;
}

static void test_kept() {
    std::string dir = scratch_name("bookmarksXXXXXX");
    if (!mkdtemp(dir.data())) return check("a folder", "none", "one");
    const std::string file = dir + "/state.db";
    Bookmark b;
    b.path = "/w/p/a.c";
    b.line = 2;
    b.note = "it's here; \"why\"?";
    b.anchor = {"start();", {"{", "", "int a;"}, {"stop();"}};
    {
        std::string why;
        const auto db = StateDb::open(file, blit_state_schema({}), &why);
        if (!db) return check("opened", why, "");
        check("kept", bookmark_keep(*db, &b, 1000) && b.id > 0 ? "yes" : "no", "yes");
        Bookmark other;
        other.path = "/w/p/a.c";
        check("another", bookmark_keep(*db, &other, 1000) ? "yes" : "no", "yes");
        b.line = 7, b.lost = true;
        check("written again", bookmark_keep(*db, &b, 2000) ? "yes" : "no", "yes");
        check("forgotten", bookmark_forget(*db, other.id) ? "yes" : "no", "yes");
    }
    std::string why;
    const auto db = StateDb::open(file, blit_state_schema({}), &why);
    if (!db) return check("opened again", why, "");
    check("all of it, in the next session", all_of(*db), std::to_string(b.id) + " /w/p/a.c:7 lost [it's here; \"why\"?] start(); <{ < <int a; >stop();; ");
    std::filesystem::remove_all(dir);
}

int main() {
    test_find();
    test_places();
    test_rows();
    test_kept();
    if (!failed) std::printf("bookmarks: ok\n");
    return failed ? 1 : 0;
}

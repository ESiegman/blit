// A Markdown text's lists, quotes and tables by the keys (src/editor/notelists.hpp, and
// markdown_table_go of tableedit.hpp): items put under others and out
// again, moved with what is under them, started and ended by Enter, their
// numbers counted again; a table's cells gone through, lined up on the way.
#include <cstdio>
#include <string>

#include "notelists.hpp"
#include "tableedit.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// The text with its cursor as ^, before and after.
template <class Fn>
static std::string with_cursor(std::string s, Fn&& fn) {
    const size_t at = s.find('^');
    s.erase(at, 1);
    const auto r = fn(s, at);
    if (!r.found) return "not here";
    if (!r.why.empty()) return r.why;
    std::string out = apply_changes(s, r.changes);
    if (r.changes.empty() && r.cursor == 0) return "nothing";
    if (r.cursor > out.size()) return "the cursor past the end";
    return out.insert(r.cursor, "^");
}
static std::string list(const std::string& s, NoteListKey key, bool tabs = false) {
    return with_cursor(s, [&](const std::string& t, size_t at) { return note_list_key(t, at, key, tabs); });
}
static std::string table(const std::string& s, TableGo go) {
    return with_cursor(s, [&](const std::string& t, size_t at) { return markdown_table_go(t, at, go); });
}

static void test_levels() {
    using enum NoteListKey;
    check("under the one before", list("- a\n- b^\n", kIn), "- a\n  - b^\n");
    check("its own under it", list("- a\n- b^\n  - c\n    more\n\n    a paragraph\n- d", kIn), "- a\n  - b^\n    - c\n      more\n\n      a paragraph\n- d");
    check("beside those there", list("- a\n   * x\n- b^", kIn), "- a\n   * x\n   * b^");
    check("the first has none before it", list("- a^\n- b", kIn), "It is the first item of its list: there is none before it to put it under");
    check("the first under another", list("- a\n  - b^", kIn), "It is the first item of its list: there is none before it to put it under");
    check("numbers", list("1. a\n2. b^\n3. c\n", kIn), "1. a\n   1. b^\n2. c\n");
    check("numbers under a bullet's", list("- a\n  - x\n1. b^", kIn), "- a\n  - x\n  - b^");
    check("out", list("- a\n  - b^\n    - c\n- d", kOut), "- a\n- b^\n  - c\n- d");
    check("out into numbers", list("1. a\n   - b^\n2. c", kOut), "1. a\n2. b^\n3. c");
    check("out of nothing", list("- a^", kOut), "It is not under another item");
    check("a task", list("- [ ] a\n- [x] b^", kIn), "- [ ] a\n  - [x] b^");
    check("tabs", list("- a\n\t- x\n- b^\n\t- c", kIn), "- a\n\t- x\n\t- b^\n\t\t- c");
    check("tabs asked for", list("- a\n- b^", kIn, true), "- a\n\t- b^");
    check("in a quote", list("> - a\n> - b^\n> text", kIn), "> - a\n>   - b^\n>   text");
    check("from a line that goes on", list("- a\n- b\n  mo^re", kIn), "- a\n  - b\n    mo^re");
    check("no list", list("a ^b", kIn), "not here");
    check("a stray return before its mark", list("- a\n\r- b^", kIn), "not here");
    check("code", list("```\n- a\n- b^\n```", kIn), "not here");
    check("ten and more", list("9. a\n   - x\n   - y\n1. b^\n", kIn), "9. a\n   - x\n   - y\n   - b^\n");
}

static void test_moves() {
    using enum NoteListKey;
    check("down", list("- a^\n  - x\n- b\n- c", kDown), "- b\n- a^\n  - x\n- c");
    check("up", list("- a\n  - x\n- b^\n- c", kUp), "- b^\n- a\n  - x\n- c");
    check("numbers up", list("1. a\n2. b^\n3. c", kUp), "1. b^\n2. a\n3. c");
    check("numbers from five", list("5. a^\n6. b\n7. c", kDown), "5. b\n6. a^\n7. c");
    check("the last", list("- a\n- b^", kDown), "It is the last item of its list");
    check("the first", list("- a^\n- b", kUp), "It is the first item of its list");
    check("not out of its own", list("- a\n  - x^\n- b", kDown), "It is the last item of its list");
    check("apart", list("- a^\n\n- b\n", kDown), "- b\n\n- a^\n");
    check("nine and ten", list("8. a\n9. b^\n   under\n10. c\n    too", kDown), "8. a\n9. c\n   too\n10. b^\n    under");
}

static void test_enter() {
    using enum NoteListKey;
    check("a new one", list("- a^", kEnter), "- a\n- ^");
    check("split", list("- one ^two\n- b", kEnter), "- one\n- ^two\n- b");
    check("numbers", list("1. a^\n2. b", kEnter), "1. a\n2. ^\n3. b");
    check("a task", list("  - [x] a^\n", kEnter), "  - [x] a\n  - [ ] ^\n");
    check("before it", list("- ^a", kEnter), "- \n- ^a");
    check("the end of the list", list("- a\n- ^", kEnter), "- a\n^");
    check("a task's end", list("- [ ] a\n- [ ] ^", kEnter), "- [ ] a\n^");
    check("out a level", list("- a\n  - ^", kEnter), "- a\n- ^");
    check("in a quote", list("> - a^", kEnter), "> - a\n> - ^");
    check("one number for all", list("1. a\n1. b^\n1. c", kEnter), "1. a\n1. b\n1. ^\n1. c");
    check("one number for all, under another", list("- x\n  1) a^\n  1) b", kEnter), "- x\n  1) a\n  1) ^\n  1) b");
    check("the other lines as they were written", list("- a  \n \n- b^\n- c\t \n", kEnter), "- a  \n \n- b\n- ^\n- c\t \n");
    check("a quote", list("> a^", kEnter), "> a\n> ^");
    check("a quote split", list("> one ^ two\nx", kEnter), "> one \n> ^two\nx");
    check("a quote with no space", list(">a^", kEnter), ">a\n>^");
    check("a quote's end", list("> a\n> ^", kEnter), "> a\n^");
    check("a quote's end, only its sign", list("> a\n>^\nb", kEnter), "> a\n^\nb");
    check("a quote, from between the two characters its line ends with", list("> a\r^\nb", kEnter), "> a\r\n> ^\r\nb");
    check("a quote in a quote", list("> > a^", kEnter), "> > a\n> > ^");
    check("out of the inner quote", list("> > a\n> > ^", kEnter), "> > a\n> ^");
    check("a callout", list("> [!note] A\n> b^", kEnter), "> [!note] A\n> b\n> ^");
    check("a quote in an item", list("- a\n  > b^", kEnter), "- a\n  > b\n  > ^");
    check("an item's further line in a quote", list("> - a\n>   b^", kEnter), "> - a\n>   b\n>   ^");
    check("code in a quote", list("> ```\n>   x\n> ^\n> ```", kEnter), "> ```\n>   x\n> \n> ^\n> ```");
    check("a quote's lazy line", list("> a\nb^", kEnter), "not here");
    check("before a quote's sign", list("^> a", kEnter), "not here");
    check("a > in code", list("```\n> a^\n```", kEnter), "not here");
    check("a quote's line ends", list("> a^\r\nb\r\n", kEnter), "> a\r\n> ^\r\nb\r\n");
    check("in its mark", list("^- a", kEnter), "not here");
    check("a line that goes on", list("- a\n  b^", kEnter), "not here");
    check("a paragraph", list("a^", kEnter), "not here");
    check("above its own", list("- a^\n  - b", kEnter), "- a\n- ^\n  - b");
    check("line ends", list("- a^\r\n- b\r\n", kEnter), "- a\r\n- ^\r\n- b\r\n");
}

static void test_tables() {
    using enum TableGo;
    check("on", table("| a^ | b |\n|---|---|\n| long one | x |\n", kNext), "| a        | b^   |\n| -------- | --- |\n| long one | x   |\n");
    check("past the dashes", table("| a | b^ |\n|---|---|\n| c | d |", kNext), "| a   | b   |\n| --- | --- |\n| c^   | d   |");
    check("a new row", table("| a | b |\n|---|---|\n| c | d^ |\n\ntext", kNext), "| a   | b   |\n| --- | --- |\n| c   | d   |\n| ^    |     |\n\ntext");
    check("back", table("| a | b |\n|---|---|\n| c^ | d |", kBefore), "| a   | b^   |\n| --- | --- |\n| c   | d   |");
    check("under", table("| a | b^ |\n|---|:-:|\n| c |", kUnder), "| a   |  b  |\n| --- | :-: |\n| c   | ^    |");
    check("a row under the last", table("> | a | b |\n> |---|---|\n> | c | d^ |", kUnder), "> | a   | b   |\n> | --- | --- |\n> | c   | d   |\n> |     | ^    |");
    check("out of it", table("| a | b |\n|---|---|\n| c | d |\n|   | ^  |\n\ntext", kUnder), "| a | b |\n|---|---|\n| c | d |\n^\ntext");
    check("out of it, at the end", table("| a | b |\n|---|---|\n| c | d |\n|   | ^  |", kUnder), "| a | b |\n|---|---|\n| c | d |\n^");
    check("no table", table("a | b^\n", kNext), "not here");
    check("under it", table("| a | b |\n|---|---|\n| c | d |\n^", kNext), "not here");
}

int main() {
    test_levels();
    test_moves();
    test_enter();
    test_tables();
    if (failed == 0) std::printf("notelists ok\n");
    return failed ? 1 : 0;
}

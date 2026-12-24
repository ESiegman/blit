// A comment put into a note (codenotes.hpp): the comment at a place in each
// language's own style, its text as Markdown, what the code is left with
// (still a comment, and still the same code), and the links read back from
// both sides.
#include "codenotes.hpp"

#include <cstdio>
#include <string>

#include "notemd.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

const std::string kMark = "[[Lexer#^abc234]]";

// The text with | where the cursor is: taken out, its place.
std::string cursor(std::string text, u64* at) {
    *at = text.find('|');
    return text.erase(*at, 1);
}
std::string said(const char* lang, const std::string& with) {
    u64 at = 0;
    const std::string text = cursor(with, &at);
    const auto c = code_comment_at(text, code_style(lang), at);
    return c ? c->text : "none";
}
std::string edited(const char* lang, const std::string& with, bool move) {
    u64 at = 0;
    const std::string text = cursor(with, &at);
    const auto c = code_comment_at(text, code_style(lang), at);
    if (!c) return "none";
    const auto e = code_note_edit(text, code_style(lang), *c, kMark, move);
    return e ? apply_changes(text, {*e}) : "no edit";
}
// The code is the same without its comments, and the mark is in one.
std::string sound(const char* lang, const std::string& text) {
    CodeLexer lex(text, code_style(lang));
    std::string code;
    bool in = false;
    for (CodeToken t; (t = lex.next()).kind != CodeToken::kEnd;) {
        if (t.comment()) in = in || text.substr(t.s, t.e - t.s).find(kMark) != std::string::npos;
        else if (!t.blank()) code += text.substr(t.s, t.e - t.s) + " ";
    }
    return code + (in ? "+" : "-");
}
void both(const char* lang, const std::string& with, const std::string& moved, const std::string& copied) {
    const std::string name = std::string(lang) + ": " + with.substr(0, 30);
    check(name + " moved", edited(lang, with, true), moved);
    check(name + " copied", edited(lang, with, false), copied);
    u64 at = 0;
    const std::string was = sound(lang, cursor(with, &at));
    check(name + " moved: the code", sound(lang, moved), was.substr(0, was.size() - 1) + "+");
    check(name + " copied: the code", sound(lang, copied), was.substr(0, was.size() - 1) + "+");
}

}  // namespace

int main() {
    // C++
    both("cpp", "int a;\n  // One|\n  // two.\n  int b;\n", "int a;\n  // " + kMark + "\n  int b;\n", "int a;\n  // One\n  // two.\n  // " + kMark + "\n  int b;\n");
    both("cpp", "/** Skips.\n * More| of it.\n */\nvoid f();\n", "// " + kMark + "\nvoid f();\n", "/** Skips.\n * More of it.\n */\n// " + kMark + "\nvoid f();\n");
    both("cpp", "int a;  // why|\nint b;\n", "int a;  // " + kMark + "\nint b;\n", "int a;  // why " + kMark + "\nint b;\n");
    both("cpp", "f(/* wide| */ 3);\n", "f(/* " + kMark + " */ 3);\n", "f(/* wide " + kMark + " */ 3);\n");
    both("cpp", "// a|\r\nint b;\r\n", "// " + kMark + "\r\nint b;\r\n", "// a\r\n// " + kMark + "\r\nint b;\r\n");
    both("cpp", "int a;  // one|\n        // two\nint b;\n", "int a;  // " + kMark + "\nint b;\n", "int a;  // one\n        // two " + kMark + "\nint b;\n");
    both("c", "#define A(x) \\\n  /* add| */ \\\n  (x)\n", "#define A(x) \\\n  /* " + kMark + " */ \\\n  (x)\n", "#define A(x) \\\n  /* add " + kMark + " */ \\\n  (x)\n");
    both("css", "/* A|\n   B */\na {}\n", "/* " + kMark + " */\na {}\n", "/* A\n   B */\n/* " + kMark + " */\na {}\n");
    // Python
    both("python", "def f():\n    # One|\n    # two\n    return '# no'\n", "def f():\n    # " + kMark + "\n    return '# no'\n", "def f():\n    # One\n    # two\n    # " + kMark + "\n    return '# no'\n");
    both("python", "x = 1  # why|", "x = 1  # " + kMark, "x = 1  # why " + kMark);
    // Lua: its --[[ ]] cannot hold a [[link]].
    both("lua", "--[[ One|\n  two ]]\nlocal a\n", "-- " + kMark + "\nlocal a\n", "--[[ One\n  two ]]\n-- " + kMark + "\nlocal a\n");
    both("lua", "  f(--[[ wide| ]] 3)\n", "  -- " + kMark + "\n  f( 3)\n", "  -- " + kMark + "\n  f(--[[ wide ]] 3)\n");
    both("lua", "a = 1 -- why|\n", "a = 1 -- " + kMark + "\n", "a = 1 -- why " + kMark + "\n");
    // HDL
    both("systemverilog", "  // A| FIFO.\n  logic [7:0] q = 8'hFF;  // x\n", "  // " + kMark + "\n  logic [7:0] q = 8'hFF;  // x\n", "  // A FIFO.\n  // " + kMark + "\n  logic [7:0] q = 8'hFF;  // x\n");
    both("vhdl", "  -- A| FIFO.\n  signal q : std_logic := '1';\n", "  -- " + kMark + "\n  signal q : std_logic := '1';\n", "  -- A FIFO.\n  -- " + kMark + "\n  signal q : std_logic := '1';\n");
    // Others
    both("matlab", "%{\nOne|\n%}\nx = 1;\n", "% " + kMark + "\nx = 1;\n", "%{\nOne\n%}\n% " + kMark + "\nx = 1;\n");
    both("rust", "/// Doc|\nfn f() {}\n", "// " + kMark + "\nfn f() {}\n", "/// Doc\n// " + kMark + "\nfn f() {}\n");

    // Which comment
    check("the cursor in the code before it", said("cpp", "in|t a;  // why\n"), "why");
    check("the one the cursor is in", said("cpp", "f(/* a */ 1, /* b| */ 2);\n"), "b");
    check("after a line of others", said("cpp", "// a\n\n// b|\n"), "b");
    check("at another indentation: another", said("cpp", "// a\n  // b|\n"), "b");
    check("the lines after code are their own", said("cpp", "int a;  // one\n// two|\n"), "two");
    check("none on the line", said("cpp", "// a\nint| b;\n// c\n"), "none");
    check("in a string", said("python", "x = '# no|'\n"), "none");
    check("a script's first line", said("python", "#!/usr/bin/env| python\n# What it does\n"), "none");
    check("and not of what is under it", said("python", "#!/usr/bin/env python\n# What| it does\n"), "What it does");
    check("in a block, on any line", said("cpp", "/*\n one\n\n two|\n*/\n"), "one\n\ntwo");
    check("a language with none", said("json7", "// a|\n"), "none");

    // Its text
    check("documentation's marks", said("cpp", "/// \\brief One|\n///\n///   - in\n//! two\n"), "\\brief One\n\n  - in\ntwo");
    check("after a member", said("cpp", "int a;  ///< why|\n"), "why");
    check("rulers", said("cpp", "//--------\n// One|\n//--------\n// two\n//========\n"), "One\n\ntwo");
    check("a boxed one", said("c", "/****************\n * One|\n *   two\n ****************/\n"), "One\n  two");
    check("a list with stars stays", said("cpp", "/* Of|:\n   * one\n   two */\n"), "Of:\n* one\ntwo");
    check("no tags of it", said("c", "// Needs| #include and `#if`, not #3\n//     #define X\n"), "Needs \\#include and `#if`, not #3\n    #define X");
    check("its link left out", said("cpp", "// One\n// " + kMark + "|\n"), "One");
    check("only a link", said("cpp", "// " + kMark + "|\n"), "");
    check("nothing", said("cpp", "/**/|\n"), "");
    check("empty, starred", said("cpp", "/***/|\n"), "");
    check("no end", said("cpp", "/* on|e\n"), "one");

    // The marks
    check("written", code_note_mark("Lexer", "abc234"), kMark);
    const auto marks = code_note_marks("a\n// [[a b/C#^k3f9]] x\n[[#^zz99zz]] [[A#B]] [[x]\n#^abcd]] [[A#^NO12]] [[A#^ab]]\n");
    std::string all;
    for (const CodeNoteMark& m : marks) all += std::to_string(m.line) + ":" + std::to_string(m.from) + "-" + std::to_string(m.to) + " " + m.name + " " + m.id + "|";
    check("read", all, "1:5-20 a b/C k3f9|2:23-35  zz99zz|");
    check("an id", code_note_marks(code_note_mark("", code_note_id())).size() == 1 && code_note_id() != code_note_id() ? "yes" : "no", "yes");

    // The note's link, as the notes' own reader has it
    for (const char* path : {"/src/lab/lexer.cpp", "/src/C# (1) 50%/a_[b].cpp", "ssh://pi/home/me/x.py"}) {
        const std::string entry = code_note_entry(path, 141, "k3f9a2", "What it says.");
        const Note n = note_read("# Lexer\n\n" + entry);
        CodeNotePlace p;
        check(std::string("one link: ") + path, std::to_string(n.links.size()), "1");
        if (n.links.empty()) continue;
        check(path, code_note_place(n.links[0].target, n.links[0].heading, &p) ? p.path + " " + std::to_string(p.line) + " " + p.id : "no", std::string(path) + " 141 k3f9a2");
        check(std::string("no tags: ") + path, std::to_string(n.tags.size()), "0");
    }
    check("the entry", code_note_entry("/a/b.v", 0, "k3f9", "One\ntwo"), "[b.v](/a/b.v#L1&note=k3f9)\n\nOne\ntwo\n");
    CodeNotePlace p;
    check("a captured line's is another kind", code_note_place("/a.cpp", "L12", &p) || code_note_place("/a.cpp", "Parsing", &p) || code_note_place("", "L1&note=abcd", &p) ? "yes" : "no", "no");
    check("after a line", note_part_after("a\n", "b"), "\nb");
    check("after an empty one", note_part_after("a\n\n", "b") + note_part_after("", "b"), "bb");
    check("after none", note_part_after("a", "b"), "\n\nb");

    // What the search said
    const auto found = [](const char* text) {
        const CodeNoteFound f = code_note_found(text, "/w/lab/a.cpp");
        return std::string(f.there ? "there " : "") + f.path + (f.path.empty() ? "" : ":" + std::to_string(f.line));
    };
    check("in the file", found("there\nhere\n12:  // [[L#^abcd]]\n"), "there /w/lab/a.cpp:11");
    check("in another of its repository", found("there\nin /w/lab\nsrc/b:c.cpp:3:// [[L#^abcd]]\n"), "there /w/lab/src/b:c.cpp:2");
    check("with no repository", found("in /w\n./x/b.cpp:3:// 1:2: [[L#^abcd]]\n"), "/w/x/b.cpp:2");
    check("nowhere", found("there\nin /w\n") + "," + found("") + "," + found("there\n"), "there ,,there ");
    if (!failures) std::printf("codenotes: ok\n");
    return failures ? 1 : 0;
}

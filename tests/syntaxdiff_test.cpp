// What the syntax-aware diff (syntaxdiff.hpp) sees of a text: its tokens,
// through syntax_tokens. Comments are one token each, marked "#", their
// spacing not compared; a string is one token, its spaces kept; a number
// with a point or C++'s digit separators is one; Python's indentation at a
// line's start is a token of its own; MATLAB's and Lua's comments are
// theirs.
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "syntaxdiff.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view lang, std::string_view text, std::string_view want) {
    std::string got;
    for (const std::string& t : syntax_tokens(lang, text)) got += (got.empty() ? "" : "|") + t;
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%s]\n", what, static_cast<int>(want.size()), want.data(), got.c_str());
    ++failed;
}

int main() {
    check("C++: words, numbers, a string, punctuation one character each", "cpp", "x = 1'000 + 2.5f; s == \"a  b\";",
          "x|=|1'000|+|2.5f|;|s|=|=|\"a  b\"|;");
    check("C++: a line comment, its spacing as one space", "cpp", "f(); //  the   end\nint y;", "f|(|)|;|#// the end|int|y|;");
    check("C++: a block comment over lines, one token", "cpp", "a /* one\n   two */ b", "a|#/* one two */|b");
    check("C++: a character is one token", "cpp", "'x' '\\n' '\\'' L'\\x41'", "'x'|'\\n'|'\\''|L|'\\x41'");
    check("C++: a quote as a character starts no string", "cpp", "c = '\"'; // old  note", "c|=|'\"'|;|#// old note");
    check("Rust: a lifetime is none", "rust", "fn f<'a>(x: &'a str)", "fn|f|<|'|a|>|(|x|:|&|'|a|str|)");
    check("VHDL: a character, a tick after a name", "vhdl", "q <= '\"'; -- a  note\nif clk'event and c = '1'", "q|<|=|'\"'|;|#-- a note|if|clk|'|event|and|c|=|'1'");
    check("Python: indentation a token where a line starts indented", "python", "if x:\n    y = 'a b'\nz", "if|x|:|\n    |y|=|'a b'|\n|z");
    check("Python: # comments", "python", "a # note\n", "a|## note");
    check("MATLAB: % and %{ %} comments", "matlab", "a % one\n%{\nblock\n%}\nb", "a|#% one|#%{ block %}|b");
    check("Lua: -- comments", "lua", "x -- why\ny", "x|#-- why|y");
    check("nothing: no tokens", "cpp", "  \n\t", "");

    {
        SynChange c;
        c.name = "V::operator|", c.kind = SynChange::kChanged;
        const std::string md = syntax_diff_markdown("a.cpp", "HEAD", {c});
        if (md.find("operator\\|") == std::string::npos) std::printf("FAIL: a name with a bar in the table\n    %s\n", md.c_str()), ++failed;
    }
    // A changed definition's lines: white space aside, what went before what came; of a long one too.
    const auto lines = [](const std::string& a, const std::string& b) {
        std::string said;
        for (const SynChange& c : syntax_diff("cpp", a, {{"f", 12, 0, 0, a.size()}}, b, {{"f", 12, 0, 0, b.size()}}))
            for (const std::string& l : c.diff) said += l + "|";
        return said;
    };
    const auto same = [](std::string_view what, const std::string& got, const std::string& want) {
        if (got != want) std::printf("FAIL: %.*s\n    expected %s\n    got      %s\n", static_cast<int>(what.size()), what.data(), want.c_str(), got.c_str()), ++failed;
    };
    same("a line changed", lines("void f() {\n  a();\n  b();\n  c();\n}\n", "void f() {\n\ta();\n  b(1);\n  c();\n}\n"), " \ta();|-  b();|+  b(1);|   c();|");
    std::string longer = "void f() {\n";
    for (int i = 0; i < 3000; ++i) longer += "  g(" + std::to_string(i) + ");\n";
    std::string edited = longer + "}\n";
    edited.replace(edited.find("  g(1500);"), 10, "  h(1500);");
    same("a line of three thousand", lines(longer + "}\n", edited), "   g(1499);|-  g(1500);|+  h(1500);|   g(1501);|");
    // Moved: only what is out of the order of the others.
    const auto moved = [](const std::vector<std::string>& a, const std::vector<std::string>& b) {
        std::string text[2];
        std::vector<SynDef> defs[2];
        for (int k = 0; k < 2; ++k)
            for (const std::string& n : k ? b : a) {
                const u64 at = text[k].size();
                text[k] += "void " + n + "();\n";
                defs[k].push_back({n, 12, 0, at, text[k].size() - 1});
            }
        std::string said;
        for (const SynChange& c : syntax_diff("cpp", text[0], defs[0], text[1], defs[1]))
            if (c.moved) said += c.name + " ";
        return said;
    };
    same("one moved to the end", moved({"a", "b", "c", "d"}, {"b", "c", "d", "a"}), "a ");
    same("one moved to the start", moved({"a", "b", "c", "d"}, {"d", "a", "b", "c"}), "d ");
    same("none", moved({"a", "b", "c"}, {"a", "x", "b", "c"}), "");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}

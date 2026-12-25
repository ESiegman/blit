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
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}

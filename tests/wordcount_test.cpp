// Words counted for the status bar (wordcount.hpp), and digraphs' table (digraphs.hpp).
#include <cstdio>
#include <string>

#include "digraphs.hpp"
#include "wordcount.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, u64 got, u64 want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %llu\n    got      %llu\n", what, static_cast<unsigned long long>(want), static_cast<unsigned long long>(got));
    ++failed;
}

int main() {
    check("none", word_count(""), 0);
    check("blanks", word_count(" \n\t "), 0);
    check("plain", word_count("one two\nthree,  four."), 4);
    check("markup alone is none", word_count("# Title\n- item\n| a | b |\n---\n> \u201cquoted\u201d"), 5);
    check("a word of several parts is one", word_count("don't well-known 3.14 [link](http://x/y) \\section{Intro}"), 5);
    check("accents, other alphabets", word_count("\u00e9t\u00e9 \u041f\u0440\u0438\u0432\u0435\u0442 \ud55c\uad6d\uc5b4"), 3);
    check("dashes, signs, emoji", word_count("one\u2014two \u2013 \u2192 \u2022 \U0001F600 three"), 3);
    check("Chinese and Japanese, each character", word_count("\u4e2d\u6587\u3002\u304b\u306a abc"), 5);
    check("not UTF-8", word_count("\xff\xfe a\xc3"), 1);
    check("prose", prose_language("markdown") && prose_language("latex") && prose_language("typst"), 1);
    check("not prose", prose_language("cpp") || prose_language(""), 0);

    check("e'", digraph('e', '\''), 0xE9);
    check("the other way round", digraph('\'', 'e'), 0xE9);
    check("->", digraph('-', '>'), 0x2192);
    check("a backslash and a quote in the table", digraph('/', '/'), '\\');
    check("O\"", digraph('O', '"'), 0x150);
    check("a question mark", digraph('n', '?'), 0xF1);
    check("the euro both ways it is written", digraph('E', 'u') == 0x20AC && digraph('=', 'e') == 0x20AC, 1);
    check("Greek", digraph('W', '*'), 0x3A9);
    check("the last", digraph('s', 't'), 0xFB06);
    check("a blank first", digraph(' ', 'a'), 0xE1);
    check("none such", digraph('z', 'q'), 'q');
    check("past ASCII", digraph(0xE9, 'q'), 'q');
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("wordcount: all passed\n");
    return failed ? 1 : 0;
}

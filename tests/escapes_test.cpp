// A terminal's escape sequences left out of a program's text (escapes.hpp):
// each kind, cut in two between reads, and never a byte of the text with them.
#include <cstdio>
#include <string>
#include <string_view>

#include "escapes.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view got, std::string_view want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%.*s]\n", what, static_cast<int>(want.size()), want.data(), static_cast<int>(got.size()), got.data());
    ++failed;
}

int main() {
    const struct {
        const char* what;
        std::string_view text, plain;
    } kKinds[] = {
        {"plain text", "a b\tc\n", "a b\tc\n"},
        {"a colour", "a\x1b[1;38:2::1:2:3mred\x1b[0mb", "aredb"},
        {"a colour's end that is no letter", "\x1b[3~x\x1b[2@y", "xy"},
        {"a title to BEL", "\x1b]0;a title\x07x", "x"},
        {"a link to ESC and a backslash", "\x1b]8;;http://a/\x1b\\here\x1b]8;;\x1b\\.", "here."},
        {"a character set chosen", "\x1b(Bplain\x1b)0", "plain"},
        {"a two-byte one", "\x1b" "7a\x1b" "8b\x1b=c", "abc"},
        {"a picture's words", "\x1bPq#0;2~~\x1b\\x\x1b_Ga=T;AAAA\x1b\\y", "xy"},
        {"a newline in the middle of one is still a newline", "\x1b[3\n1mx", "\nx"},
        {"one given up (CAN)", "\x1b[3\x18mx", "mx"},
        {"one in place of another", "\x1b[3\x1b[1mx", "x"},
        {"a string another sequence ends", "\x1b]0;t\x1b[1mx", "x"},
        {"one cut short", "x\x1b[1;3", "x"},
        {"an ESC alone at the end", "x\x1b", "x"},
        {"UTF-8 beside them", "\x1b[1m\xC3\xA9\xE2\x82\xAC\x1b[m", "\xC3\xA9\xE2\x82\xAC"},
    };
    for (const auto& k : kKinds) {
        check(k.what, without_escapes(k.text), k.plain);
        // In two pieces, wherever they are cut (one scanner told both).
        for (size_t cut = 0; cut <= k.text.size(); ++cut) {
            EscapeScan scan;
            std::string out;
            for (const std::string_view part : {k.text.substr(0, cut), k.text.substr(cut)})
                for (const char c : part)
                    if (scan.take(c) == EscapeScan::kText) out += c;
            check(k.what, out, k.plain);
        }
    }
    check("carriage returns kept", without_escapes("a\r\n"), "a\r\n");
    check("and left out", without_escapes("a\r\x1b[Kb\r\n", true), "ab\n");

    // An operating system command's text is given as it ends, and no other's.
    EscapeScan scan(8);
    std::string said;
    for (const char c : std::string_view("\x1b]1337;abcdef\x07\x1bPno\x1b\\\x1b]2;t\x1b\\\x1b]3;u\x1b]4;v\x07"))
        if (scan.take(c) == EscapeScan::kOsc) said += scan.osc() + "|";
    check("operating system commands, the first bytes of each", said, "1337;abc|2;t|3;u|4;v|");

    const std::string_view s = "ab\x1b[31mcd\x1b(";
    check("past a sequence", s.substr(escape_end(s, 2)), "cd\x1b(");
    check("past one cut short", s.substr(escape_end(s, 9)), "");

    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}

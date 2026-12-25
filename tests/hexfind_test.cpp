// "Find bytes": what is typed read as a pattern, and where it is (hexfind.cpp).
#include <cstdio>
#include <string>

#include "hexfind.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n--- got\n%s\n--- want\n%s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string read(const std::string& typed) {
    HexPattern p;
    std::string why, out;
    if (!hex_pattern_parse(typed, &p, &why)) return "no: " + why;
    char b[4];
    for (size_t i = 0; i < p.bytes.size(); ++i) std::snprintf(b, sizeof b, "%02x", static_cast<unsigned char>(p.bytes[i])), out += p.any[i] ? "??" : b;
    return out;
}

static std::string at(const std::string& in, const std::string& typed, u64 from, bool back = false) {
    HexPattern p;
    std::string why;
    if (!hex_pattern_parse(typed, &p, &why)) return why;
    const u64 found = hex_pattern_find(in, p, from, back);
    return found == ~0ull ? "none" : std::to_string(found);
}

static std::string next(const std::string& in, const std::string& typed, u64 from, bool back = false) {
    HexPattern p;
    std::string why;
    if (!hex_pattern_parse(typed, &p, &why)) return why;
    bool around = false;
    const u64 found = hex_pattern_next(in, p, from, back, &around);
    return found == ~0ull ? "none" : std::to_string(found) + (around ? " around" : "");
}

int main() {
    check("bytes apart", read("7f 45 4C 46"), "7f454c46");
    check("bytes together", read("7f454c46"), "7f454c46");
    check("as C has them", read("0x7f, 0x45,0X4c"), "7f454c");
    check("escaped", read("\\x7f\\x45"), "7f45");
    check("any byte", read("7f ?? 4c??"), "7f??4c??");
    check("text", read("\"RIFF\" ?? ?? ?? ?? 'WAVE'"), "52494646????????57415645");
    check("a quote in the other's", read("'\"'"), "22");
    check("half a byte", read("7f 4"), "no: a byte is two hex digits: \"4\" has 1");
    check("no digit", read("7f zz"), "no: \"z\" is no hex digit (text goes in quotes)");
    check("a character of two bytes", read("\xC3\xA9"), "no: \"\xC3\xA9\" is no hex digit (text goes in quotes)");
    check("one ?", read("7f ? 4c"), "no: any byte is ??, two of them");
    check("0x alone", read("0x"), "no: 0x with no digits after it");
    check("no end quote", read("\"abc"), "no: the text has no closing quote");
    check("nothing", read(" "), "no: no bytes given");
    check("nothing known", read("?? ??"), "no: every byte of it is ??");

    // (Across what the view shows as two rows: bytes 14 to 17.)
    std::string in(40, '\0');
    in[14] = '\xde', in[15] = '\xad', in[16] = '\xbe', in[17] = '\xef';
    check("across two rows", at(in, "de ad be ef", 0), "14");
    check("from where it is", at(in, "de ad be ef", 14), "14");
    check("past it", at(in, "de ad be ef", 15), "none");
    check("any at its start", at(in, "?? ad be", 0), "14");
    check("any in it", at(in, "de ?? ?? ef", 3), "14");
    check("longer than the file", at("ab", "\"abc\"", 0), "none");
    check("the whole of it", at("abc", "\"abc\"", 0), "0");
    check("at the very end", at("xxab", "\"ab\"", 0), "2");
    check("over itself", at("aaab", "\"aab\"", 0), "1");
    check("a start that is not it", at("abxabc", "\"abc\"", 0), "3");
    check("back", at("ab ab ab", "\"ab\"", 5, true), "3");
    check("back from past the end", at("ab ab ab", "\"ab\"", ~0ull, true), "6");
    check("back, none", at("  ab", "\"ab\"", 1, true), "none");

    check("the next", next("ab ab ab", "\"ab\"", 0), "3");
    check("on from the start", next("ab ab ab", "\"ab\"", 6), "0 around");
    check("the one before", next("ab ab ab", "\"ab\"", 6, true), "3");
    check("on from the end", next("ab ab ab", "\"ab\"", 0, true), "6 around");
    check("the only one, again", next("  ab", "\"ab\"", 2), "2 around");
    check("not there", next("ab", "\"x\"", 0), "none");
    if (failed) return 1;
    std::printf("hexfind: ok\n");
    return 0;
}

// "Find bytes": what is typed read as a pattern, and where it is (hexfind.cpp);
// which byte each row starts at, as the rows are edited (hexindex.cpp); and a
// struct's floating values (hexrows.cpp).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <string>

#include "hexfind.hpp"
#include "hexindex.hpp"
#include "hexrows.hpp"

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

// Where the rows start, and the row each byte is on, as counted from the top.
static std::string starts(HexRowIndex& index, const Editor& ed) {
    u64 at = 0;
    const u64 lines = ed.buf.line_count();
    for (u64 l = 0; l < lines; ++l) {
        std::string row;
        hex_parse_row(ed.buf.text(ed.buf.line_start(l), ed.line_end(l) - ed.buf.line_start(l)), &row);
        if (index.first(ed.buf, l) != at) return "row " + std::to_string(l) + " at " + std::to_string(index.first(ed.buf, l)) + ", not " + std::to_string(at);
        for (u64 i = 0; i < row.size(); ++i)
            if (index.row_of(ed.buf, at + i) != l) return "byte " + std::to_string(at + i) + " on row " + std::to_string(index.row_of(ed.buf, at + i)) + ", not " + std::to_string(l);
        at += row.size();
    }
    if (index.first(ed.buf, lines) != at) return "bytes: " + std::to_string(index.first(ed.buf, lines)) + ", not " + std::to_string(at);
    return index.row_of(ed.buf, at) == lines ? "right" : "a byte past the last is on a row";
}

static void rows_edited() {
    std::string rows = hex_rows(std::string(16 * 1000 + 5, 'x'));
    rows.pop_back();
    Editor ed;
    ed.open_bytes({}, rows);
    HexRowIndex index;
    index.made(ed.buf);
    ed.listen(&index);
    check("as made", starts(index, ed), "right");
    const u64 before = index.rows_read();
    const u64 digit = ed.buf.line_start(900) + hex_column(3);
    ed.replace(digit, digit + 2, "ff");
    check("a digit typed over: where a row far down starts", std::to_string(index.first(ed.buf, 950)), std::to_string(950 * 16));
    const u64 put = ed.buf.line_start(500) + hex_column(3);
    ed.replace(put, put, "00 ");
    check("a byte put in: the rows after it start one later", std::to_string(index.first(ed.buf, 950)), std::to_string(950 * 16 + 1));
    check("only the rows edited are read again", std::to_string(index.rows_read() - before), "2");
    check("and are right", starts(index, ed), "right");
    std::mt19937 rand(7);
    for (int i = 0; i < 400; ++i) {
        // (one to three edits between two looks: digits, a byte, half a byte, whole rows, a row cut in two)
        for (u32 n = rand() % 3 + 1; n; --n) {
            const u64 line = rand() % ed.buf.line_count(), at = std::min(ed.buf.line_start(line) + hex_column(rand() % 16), ed.line_end(line));
            const u64 cut = std::min(ed.buf.size(), ed.buf.line_start(line) + (rand() % 5) * 79);
            switch (rand() % 6) {
                case 0: ed.replace(at, std::min(at + 2, ed.line_end(line)), "a5"); break;
                case 1: ed.replace(at, at, "00 "); break;
                case 2: ed.replace(at, std::min(at + 3, ed.line_end(line)), ""); break;
                case 3: ed.replace(at, std::min(at + 1, ed.line_end(line)), ""); break;
                case 4: ed.replace(ed.buf.line_start(line), cut, ""); break;
                default: ed.replace(at, at, "\n00000000  01 02 03\n00000000  04 "); break;
            }
        }
        if (const std::string got = starts(index, ed); got != "right") return check(("after edits " + std::to_string(i)).c_str(), got, "right");
    }
    ed.undo();
    check("undone", starts(index, ed), "right");
    ed.replace(0, ed.buf.size(), "");
    check("nothing left", starts(index, ed), "right");
    ed.open_bytes({}, "00000000  01 02");
    check("another text in its place", starts(index, ed), "right");
    ed.unlisten(&index);
}

static void struct_values() {
    const auto value = [](auto v, bool big = false) {
        StructField f;
        f.size = sizeof v, f.kind = 'f';
        u8 b[sizeof v];
        std::memcpy(b, &v, sizeof v);
        if (big) std::reverse(b, b + sizeof v);
        return struct_value(f, b, big);
    };
    check("a double, with all it has", value(3.141592653589793), "3.141592653589793");
    check("one that needs no more", value(0.5), "0.5");
    check("big-endian", value(1234567.25, true), "1234567.25");
    check("a float, as a float", value(3.1415927f), "3.1415927");
    check("a float's tenth", value(0.1f), "0.1");
    check("below nothing", value(-0.0), "-0");
    check("no number", value(-std::numeric_limits<double>::infinity()), "-inf");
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
    rows_edited();
    struct_values();
    if (failed) return 1;
    std::printf("hexfind: ok\n");
    return 0;
}

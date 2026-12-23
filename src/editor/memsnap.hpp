#pragma once
// Snapshots of a chip's memory, and two of them compared byte by byte: a
// snapshot as a file (a line of JSON that says what it is, then the bytes),
// where two differ, and the comparison laid out as a tab's text, sixteen
// bytes a row, the one beside the other, the rows that are the same folded
// away. Knows no window, no debugger and no file: bytes in, text out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct MemSnapshot {
    std::string name;  // what was asked for ("rx_buf", "0x20000000")
    std::string when;  // "2026-12-23 14:02:11"
    u64 addr = 0;
    std::string bytes;
};
std::string memsnap_text(const MemSnapshot& s);
// False when it is no snapshot of blit's (or one cut short).
bool memsnap_read(std::string_view file, MemSnapshot* out);
// Its first line alone, from the file's first few KB: no bytes, but how many.
bool memsnap_head(std::string_view start, MemSnapshot* out, u64* length);

// "ADDRESS or EXPRESSION, LENGTH" as typed: the length in decimal, in hex
// or with K or M after it (0: none typed). False, with why.
bool memsnap_ask(std::string_view typed, std::string* expr, u64* len, std::string* why);
// The one number in a debugger's answer to print/x ("$1 = 0x20000010",
// "$2 = 64"); false when it is something else (a struct, an error).
bool memsnap_number(std::string_view said, u64* value);
constexpr u64 kMemSnapMost = 16u << 20;

// Where two snapshots differ: runs of bytes, by their place in what both
// hold. Two that overlap in memory are compared address by address; two
// that do not (the same buffer elsewhere in another build), from the start
// of each. What only one holds is not compared, and is said.
struct MemDiff {
    u64 a = 0, b = 0, len = 0;  // (where each one's compared part starts in it, and how long that is)
    bool by_address = true;
    struct Run {
        u64 at = 0, len = 0;  // (from the compared part's start)
    };
    std::vector<Run> runs;
    u64 differ = 0;  // bytes
};
MemDiff mem_diff(const MemSnapshot& a, const MemSnapshot& b);

// The tab: a heading, then the rows. Styles: 0 plain, 3 a byte that differs, 4 quiet.
struct MemDiffText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<u64> addrs;  // each line's address (its first byte in `b`), ~0 a line that is none
    std::vector<u32> differing;  // the lines that have a byte that differs
};
MemDiffText mem_diff_text(const MemSnapshot& a, const MemSnapshot& b, const MemDiff& d, bool whole);
// The snapshot in a line ("14:02:11  rx_buf  0x20000010, 256 bytes").
std::string memsnap_words(const MemSnapshot& s, u64 length);
inline std::string memsnap_words(const MemSnapshot& s) { return memsnap_words(s, s.bytes.size()); }

}  // namespace blit

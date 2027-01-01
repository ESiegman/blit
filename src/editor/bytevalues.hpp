#pragma once
// Bytes as values, the same in every view of bytes (the hex view, the binary
// inspector's Hex tab, the struct decoder of a selection): a C struct's
// fields listed with their values, which of a row's bytes each is in, what
// is said where the bytes end before it does; and the numbers and times that
// the bytes at a place are, read by the hover's decoder (valuedecode.hpp).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "valuedecode.hpp"

namespace blit {

struct StructLayout;

// A struct laid over bytes: `bytes` are those from its first one on, as many
// as may be read.

// "struct hdr at 0x40 (8 bytes, big-endian)"; `where`: "at 0x40", "over 7 bytes selected".
std::string struct_title(const StructLayout& s, std::string_view where);
// A line for each field, and for each run of padding between them or after
// the last, in columns: "+0x0004  u16  ver  0x0002 (2)". Where a field is a
// bit-field its bit is after the byte: "+0x0004.3".
struct StructLine {
    std::string at, type, name;  // (each as wide as its column, the gap after it with it)
    std::string value;
    int field = -1;  // which (-1: padding)
};
std::vector<StructLine> struct_lines(const StructLayout& s, std::string_view bytes);
// Both as a tab's text, a line each, and where its colours change (off:
// style, as App::view_tab_fill takes them: 3 the title, 4 muted, 0 plain).
struct StructPage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    void add(std::string_view line, u8 in);
};
StructPage struct_page(const StructLayout& s, std::string_view where, std::string_view bytes);

// The struct on one row of bytes: the row's first byte is `row` after the
// struct's first (negative: before it), and it has `count`. Each run of the
// row's bytes [from, to) that a field is in (a byte that bit-fields share is
// the first one's), in order; and the fields that start on it, as
// "ver=0x0002", to be said after the row.
struct StructRow {
    struct Run {
        u32 from, to;
        size_t field;
    };
    std::vector<Run> runs;
    std::vector<std::pair<size_t, std::string>> notes;
};
StructRow struct_row(const StructLayout& s, std::string_view bytes, i64 row, u32 count);

// The bytes at a place in a view of bytes: as many of the next eight as
// there are, its offset or address, and which order the view reads them in.
struct BytesHere {
    std::string bytes;
    u64 at = 0;
    bool big = false;
    bool laid = false;  // a struct is laid over the view
};
// What they are, a line each: the byte; the next two, four and eight as
// integers and floating-point numbers, in the view's order and then the
// other one's; and the time they count to, if it is one. (None: no bytes.)
std::vector<ValueRow> byte_values(const BytesHere& here);

}  // namespace blit

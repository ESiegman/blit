#pragma once
// A file's bytes as rows to read and edit (apphex.cpp's hex view), and C
// structs laid over them.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// "00000010  7f 45 4c 46 02 01 01 00  00 00 00 00 00 00 00 00  |.ELF............|":
// 16 bytes a row, from `base`.
std::string hex_rows(std::string_view bytes, u64 base = 0);
std::string hex_row(std::string_view bytes, u64 offset);
// The rows read back: each row's two-digit bytes after its offset, up to
// its "|" (what is after that is not read). False, with which row and why,
// at anything else.
bool hex_parse(std::string_view rows, std::string* bytes, std::string* why);
// The bytes on one row (as hex_parse reads it), and where in the row byte
// `i` of it is written (its first digit's column).
bool hex_parse_row(std::string_view row, std::string* bytes);
size_t hex_column(size_t i);

// Bytes lit in a hex view for something beside it that is of them: the
// first `head` a tint alone (a value's key, its length), the rest inked,
// and a note after the row they start on.
struct HexLit {
    u64 from = 0, len = 0;
    u32 head = 0;
    std::string note;
};

// A C struct: its fields, each at its offset.
struct StructField {
    std::string name, type;
    u64 offset = 0;   // (a bit-field's: the byte its first bit is in)
    u32 size = 1;     // of one element
    u32 count = 1;    // an array's elements
    char kind = 'u';  // 'u' unsigned, 'i' signed, 'f' floating, 'c' a character, 'p' a pointer
    // A bit-field's: how many bits (0: it is none), and which of its first
    // byte's they begin at, counted as the compiler fills them: from the
    // lowest on a little-endian machine, from the highest on a big-endian one.
    u32 bits = 0, bit = 0;
    // The bytes it is in.
    u64 bytes() const { return bits ? (u64{bit} + bits + 7) / 8 : u64{size} * count; }
};
struct StructLayout {
    std::string name;
    std::vector<StructField> fields;
    u64 size = 0;
    bool packed = false, big_endian = false;
    u32 bits = 64;  // the machine's word it was laid out for
    // "24 bytes, packed, big-endian, 32-bit" (a 64-bit one, of which nothing need be said, says nothing).
    std::string said() const;
};
// The sizes of C's types that a machine's compiler chooses, and the most it
// aligns one to: a 64-bit Unix's, unless said.
struct StructAbi {
    u32 integer = 4, longs = 8, pointer = 8, real = 8, align = 8;  // (pointer: size_t's too; real: a double's)
};
// The machine's that a file is for, by its first 20 bytes: an ELF's (its
// class, and the few machines that differ); else the 64-bit one's.
StructAbi struct_abi(std::string_view head);
// "struct { u32 magic; u16 ver; }" (or a struct's whole declaration from
// a header, typedef'd or not): its fields at C's offsets (each aligned to
// its size, unless "packed" is in it: __attribute__((packed)), or the word
// alone; bit-fields side by side as GCC and clang put them). After it, "big" reads the values big-endian, and "32" or "64" lays
// it out for a machine of so many bits, whatever `abi` is.
bool struct_parse(std::string_view text, StructLayout* out, std::string* why, StructAbi abi = {});
// A struct's name with those words after it ("hdr 32 big"): taken off the
// name, and given back with a space before each.
std::string struct_words(std::string* name);
// Where a struct of that name is declared in a text: the declaration's
// bytes, from "struct" or "typedef" to its ";" (empty if it is not there).
std::string_view struct_find(std::string_view text, std::string_view name);
// A grep -E pattern that a line of every such text matches (and few others:
// not one that only uses the struct).
std::string struct_find_regex(std::string_view name);
// A field's value in the bytes at `p` (as many as it takes), as text.
std::string struct_value(const StructField& f, const u8* p, bool big_endian);

}  // namespace blit

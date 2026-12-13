#pragma once
// A number written in the code, split into the named fields of what it is
// written to (after livelits: Omar et al., PLDI 2021): a peripheral
// register's, from the SVD, for C; a packed struct's, from its typedef,
// for SystemVerilog. A field changed, the number written again as it was
// (its base, its digits, its suffix or size).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Svd;

struct Literal {
    size_t begin = 0, end = 0;  // where in the line (bytes)
    u64 value = 0;
    int base = 16;               // 16, 2, 10 (8: C's leading 0)
    size_t digits = 0;           // as written (none of the prefix, the suffix or '_' and '\'')
    std::string prefix, suffix;  // "0x", "0b", "8'h", "'h"; "u", "UL"
    bool verilog = false;
    bool upper = false;    // its digits in upper case
    bool grouped = false;  // its digits in groups (C's ', Verilog's _)
    u32 size = 0;          // (Verilog's N'h: N)
};

// The number at (or touching) a column of a line: C's 0x, 0b, decimal
// (with u, l suffixes and ' separators), Verilog's N'h, N'b, N'd, 'h
// (with _ separators). False if there is none.
bool literal_at(std::string_view line, size_t col, bool verilog, Literal* out);
// The number written again with this value, as the literal was: its base
// and prefix, as many digits as it had (more if the value needs them;
// Verilog's '_' groups of four kept if it had them), its suffix.
std::string literal_text(const Literal& lit, u64 value);

struct BitField {
    std::string name, description;
    u32 lsb = 0, width = 1;
    std::vector<std::pair<std::string, u64>> values;  // named values (an SVD's enumeratedValues, an enum's)
    u64 get(u64 v) const { return width >= 64 ? v >> lsb : v >> lsb & ((u64{1} << width) - 1); }
    u64 put(u64 v, u64 f) const {
        const u64 m = (width >= 64 ? ~u64{0} : (u64{1} << width) - 1) << lsb;
        return (v & ~m) | (f << lsb & m);
    }
};

// What a C literal is written to, by the text before it on its line:
// "PERIPH->REG =" (|=, &=, ^= too), "WRITE_REG(PERIPH->REG, ", "PERIPH.REG =".
bool c_register_target(std::string_view before, std::string* periph, std::string* reg);
// That register's fields in the SVD (a peripheral derived from another
// has its registers); false, with why, where it has none.
bool svd_fields(const Svd& svd, const std::string& periph, const std::string& reg, std::vector<BitField>* out, u32* size, std::string* why);

// The packed structs a SystemVerilog text declares (typedef struct packed
// { ... } NAME;), by name: each field's place counted from the last one's
// lowest bit. Fields of a width that is not a plain number, or of a type
// that is not logic, bit, reg or another packed struct or enum declared
// before, make it unknown (left out).
struct PackedStruct {
    std::string name;
    u32 width = 0;
    std::vector<BitField> fields;  // (the first declared, the highest bits, first)
};
std::vector<PackedStruct> packed_structs(std::string_view text);
// The type a Verilog literal is given by the text before it: "NAME_t x =",
// "localparam NAME_t X =", "parameter NAME_t X =", "NAME_t'(" ("" none).
std::string verilog_target(std::string_view before);

// The list a literal's fields are shown as: one row a field, highest first:
// "NAME [HI:LO] = VALUE (NAMED)  description".
std::vector<std::string> field_rows(const std::vector<BitField>& fields, u64 value);

}  // namespace blit

#pragma once
// How many bits a signal has and where each is, from its declaration as
// rtlmodel.hpp keeps it (RtlWidth) and the values of the parameters it is
// written with: a type's own (a typedef, a struct's fields together,
// VHDL's record), a range's ("W-1:0", "7 downto 0"), and how many of them
// an array holds. What the names of a module are worth comes from
// cdcsource.hpp, which reads the design.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hdlexpr.hpp"
#include "hdlindex.hpp"
#include "rtlmodel.hpp"

namespace blit {

using RtlTypes = std::map<std::string, RtlWidth>;

// A range as declared: [7:0], (0 to 15); its right end is the lowest bit.
struct RtlRange {
    i64 left = 0, right = 0;
    u64 count() const { return static_cast<u64>(left < right ? right - left : left - right) + 1; }
    bool holds(i64 v) const { return left < right ? v >= left && v <= right : v >= right && v <= left; }
    // How far above the lowest an index is, and the index that far above it.
    u64 above(i64 v) const { return static_cast<u64>(left < right ? right - v : v - right); }
    i64 at(u64 up) const { return left < right ? right - static_cast<i64>(up) : right + static_cast<i64>(up); }
};

// What a declaration makes, taken apart: `array` of `packed` of its fields
// (or of single bits), the outermost range first.
struct RtlShape;
struct RtlMember;
struct RtlShape {
    std::vector<RtlRange> array, packed;
    std::vector<RtlMember> fields;  // in the order declared, the highest bits first
    bool side_by_side = false;      // the fields are bits of one number
    u64 element() const;            // the bits of one without its ranges
    u64 bits() const;               // of one of the array's
    u64 all() const;                // of the array together
};
struct RtlMember {
    std::string name;
    u64 lsb = 0;  // (side_by_side: its place in its struct)
    RtlShape shape;
};

struct RtlBits {
    u64 bits = 1;            // of one element
    std::vector<u64> array;  // (an array's: how many, a dimension each)
};

// Each none where it cannot be told: a type not in `types`, a range of a
// name with no value.
std::optional<RtlShape> rtl_shape(const RtlWidth& w, const RtlTypes& types, const HdlExpr::Lookup& value);
std::optional<RtlBits> rtl_bits(const RtlWidth& w, const RtlTypes& types, const HdlExpr::Lookup& value);
// A number and a range as written; $bits(a type) too. "16", an array's [16], is 0 to 15.
std::optional<i64> rtl_number(std::string_view text, const RtlTypes& types, const HdlExpr::Lookup& value);
std::optional<RtlRange> rtl_range(std::string_view text, const RtlTypes& types, const HdlExpr::Lookup& value);

// A module's parameters, each worth its default (what it is as a top).
// (It keeps a reference to `m`.)
HdlExpr::Lookup hdl_param_defaults(const HdlModule& m);
// The bits of a Verilog module's port as a top: every packed range it has
// ("[W-1:0]", "[3:0][7:0]"). None for one that cannot be told: of a type by
// name, an array, a range of names that are not the module's parameters.
std::optional<u32> hdl_port_bits(const HdlModule& m, const HdlPort& p);

// "8 bits", "1 bit", "16 × 8 bits".
std::string rtl_bits_text(const RtlBits& b);

// An expression without the packages its names are given with (pkg::W: W).
std::string rtl_unscoped(std::string_view text);
// The values of the files' packages' constants, by name: those that can be
// worked out, and of a name two packages give different values, none.
std::map<std::string, u64> rtl_constants(const std::vector<const RtlFile*>& files);
// One of them, by its name alone or with its package's (work.pkg.w).
bool rtl_constant(const std::map<std::string, u64>& all, const std::string& name, u64* value);

}  // namespace blit

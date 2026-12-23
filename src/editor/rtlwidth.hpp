#pragma once
// How many bits a signal has, from its declaration as rtlmodel.hpp keeps
// it (RtlWidth) and the values of the parameters it is written with: a
// type's own (a typedef, a struct's fields together, VHDL's record), a
// range's ("W-1:0", "7 downto 0"), and how many of them an array holds.
#include <optional>
#include <vector>

#include "hdlexpr.hpp"
#include "rtlmodel.hpp"

namespace blit {

struct RtlBits {
    u64 bits = 1;            // of one element
    std::vector<u64> array;  // (an array's: how many, a dimension each)
};

// None where it cannot be told: a type not in `types`, a range of a name
// with no value.
std::optional<RtlBits> rtl_bits(const RtlWidth& w, const std::map<std::string, RtlWidth>& types, const HdlExpr::Lookup& value);

// "8 bits", "1 bit", "16 × 8 bits".
std::string rtl_bits_text(const RtlBits& b);

}  // namespace blit

#pragma once
// A floating-point value looked at closely, as a tab's text: its bits apart
// (sign, exponent, fraction), what kind of number it is, exactly what it is
// worth, the numbers next to it, what rounding does between it and the next
// one and into smaller formats, and how many steps (ULPs) it is from another
// value. All on the bits themselves (numformat.hpp): a NaN's payload and a
// literal's digits never go through a double. Pure: appfloats.cpp has the tab.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "numformat.hpp"
#include "viewtext.hpp"

namespace blit {

struct FloatLook {
    std::string from;     // whose it is ("v0 lane 1", "tb.x at 20 ns")
    std::string written;  // a number as it is written, rounded to the format ("": its bytes are it)
    std::string bytes;    // its bytes, and as many after them as may be read in a wider format
    bool big = false;     // the order they are read in
    bool memory = false;  // they are bytes of a file or of memory (else a number's bits, `big` as they were)
    NumFormat format;
    FloatRound round = FloatRound::kEven;
    std::string other;    // another value, as typed: how far it is ("": none)
};
// A number's bits as its bytes, highest first.
std::string float_bytes(u64 raw, u32 bits);

// The formats it can be looked at in: of bytes of memory, all there are enough of;
// of a number's bits, those as wide as it is.
std::vector<NumFormat> float_look_formats(const FloatLook& l);
std::string float_format_words(const NumFormat& f);  // "f32 · 8 bits of exponent, 23 of fraction"
inline constexpr FloatRound kFloatRounds[] = {FloatRound::kEven, FloatRound::kAway, FloatRound::kZero, FloatRound::kUp, FloatRound::kDown};
std::string float_round_words(FloatRound r);  // "to nearest, a tie to even"

// Its bits in the format; false: why there are none.
bool float_look_bits(const FloatLook& l, u64* raw, std::string* why);
void float_page(ViewText* out, const FloatLook& l);

}  // namespace blit

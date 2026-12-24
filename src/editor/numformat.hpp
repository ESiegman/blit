#pragma once
// The formats a number is kept in, in a chip or a program: whole numbers of
// 1 to 64 bits (u8, i12), fixed point (Q1.15, UQ0.16: the bits before and
// after the point, the sign's among them) and floating point (f16, bf16,
// f32, f64, and 8 bits: e4m3 and e5m2 as the Open Compute Project has them,
// e4m3fnuz and e5m2fnuz as AMD's MI300 does). A value made into its bits, rounded and held to the format's
// limits, and read back. Pure: datagen.cpp writes tables in them.
#include <string>
#include <string_view>

#include "calc.hpp"
#include "common.hpp"

namespace blit {

struct NumFormat {
    enum Kind : u8 { kUnsigned, kSigned, kFloat } kind = kUnsigned;
    u32 bits = 8;
    u32 frac = 0;      // bits after the point (a float's: its mantissa's)
    // What a float does with its last codes: infinities and NaNs in all of
    // the largest exponent's (IEEE 754's way); one NaN of each sign and no
    // infinity; or one NaN, where -0 would be, and an exponent one lower.
    enum Special : u8 { kIeee, kNanLast, kNanMinusZero } special = kIeee;
    std::string text() const;  // "u8", "Q1.15", "bf16"
    u64 mask() const { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }
    bool operator==(const NumFormat&) const = default;
};
// "u8", "i12", "Q1.15", "UQ0.16", "f32", and C's names (uint8_t, float);
// false and why if it is none.
bool num_format_parse(std::string_view s, NumFormat* out, std::string* why);

enum class NumRound : u8 { kNearest, kFloor, kZero };        // (nearest: a half away from zero; a float always to nearest, a half to even)
enum class NumOverflow : u8 { kSaturate, kWrap, kError };    // (a float: never wraps)

// The value's bits in the format, the low ones of `raw`; *fits false where
// it was beyond the limits (held there, or wrapped). An integer goes to u64
// as its 64 bits are. False: it is not a number (or infinite).
bool num_encode(const CalcValue& v, const NumFormat& f, NumRound round, bool wrap, u64* raw, bool* fits);
// The bits as a signed integer (an unsigned format's: as they are).
i64 num_signed(u64 raw, const NumFormat& f);
// The value they stand for (a float's NaN and infinities too).
double num_value(u64 raw, const NumFormat& f);

// A float format's largest number, its smallest normal one, and the step
// between two of its numbers near a value (that of the last ones, beyond them).
double num_float_max(const NumFormat& f);
double num_float_normal(const NumFormat& f);
double num_float_step(double v, const NumFormat& f);

}  // namespace blit

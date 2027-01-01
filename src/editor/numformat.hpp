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

// ---- a float looked at closely: on its bits alone, never through a double
// of the host's (which would quiet a NaN, and round twice).

enum class FloatClass : u8 { kZero, kSubnormal, kNormal, kInfinite, kQuietNan, kSignalNan, kNan };  // (kNan: of a format with only one)
FloatClass num_float_class(u64 raw, const NumFormat& f);
// The next number above or below, an infinity after the largest; both zeros
// are one place (the next above -0 is the smallest subnormal). False: none is there, or it is a NaN.
bool num_float_next(u64 raw, const NumFormat& f, bool up, u64* out);
// How many such steps apart two are (ULPs); false: one is a NaN.
bool num_float_apart(u64 a, u64 b, const NumFormat& f, u64* steps);

enum class FloatRound : u8 { kEven, kAway, kZero, kUp, kDown };  // (the nearest, a tie to even or away from 0; toward 0; up; down)
// A number rounded to a format, and how: what was left over was nothing, less
// than half a step, half (a tie) or more; the result is below the number (-1),
// it, or above (1), by `off` steps of the format there; or it was too large.
struct FloatMade {
    enum Left : u8 { kNothing, kLess, kTie, kMore } left = kNothing;
    u64 raw = 0;
    int moved = 0;
    double off = 0;
    bool too_large = false;
};
// sig * 2^exp (sig below 2^63) in an IEEE 754 format.
FloatMade num_float_make(bool negative, u64 sig, i32 exp, const NumFormat& f, FloatRound round);
// A finite one as such a number; false: it is none.
bool num_float_open(u64 raw, const NumFormat& f, bool* negative, u64* sig, i32* exp);
// One in another IEEE 754 format. A NaN stays one, quiet, with the high bits
// of its payload, as processors convert it (kLess: bits of it were lost).
FloatMade num_float_to(u64 raw, const NumFormat& from, const NumFormat& to, FloatRound round);
// A decimal number ("-1.5e3"), rounded once from its digits; false: it is none.
bool num_float_read(std::string_view text, const NumFormat& f, FloatRound round, FloatMade* out);

}  // namespace blit

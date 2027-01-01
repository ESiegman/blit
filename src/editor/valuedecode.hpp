#pragma once
// A value in a line of text decoded, for the hover over it: a number in every
// base, as the bits of a floating-point number (sign, exponent, fraction),
// with its bytes swapped, as the time it counts to; Base64 as its text or
// bytes; a JWT as its header and claims. Each is a form it can be typed in
// again, the line's own text for it then made anew, as it was written (its
// base, its digits, its alphabet). Pure: nothing here is sent, kept or
// logged, and why something cannot be never repeats what was typed.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "numformat.hpp"

namespace blit {

// One way to see the value, and to change it.
struct ValueForm {
    std::string name;  // "hex", "f32", "f32 parts", "payload", "exp"
    std::string text;  // it that way, as it can be typed
    u32 id = 0;        // which it is, to value_encode
};
// A line of the hover; form: the one it shows (-1: several, or none of them).
struct ValueRow {
    std::string text;
    int form = -1;
    bool muted = false;
};

struct DecodedValue {
    enum Kind : u8 { kNumber, kBase64, kJwt } kind = kNumber;
    size_t start = 0, end = 0;  // its bytes in the line (a number's sign with it)
    std::vector<ValueForm> forms;
    std::vector<ValueRow> rows;  // (none: it can be changed, but there is nothing to say of it)
    // Whether it may hold a secret: what is typed for it is not to be kept.
    bool secret() const { return kind != kNumber; }
};

struct ValueAsk {
    bool c_octal = false;  // 017 is octal, as in C
    bool wanted = false;   // the user asked for it here: a word that may be Base64 is taken as it
    i64 now = 0;           // seconds since 1970, for a token that has expired (0: not said)
    // Local time ahead of UTC then, in seconds (none: only UTC is shown).
    i64 (*local)(i64 utc) = nullptr;
};

// The value at or around byte `at` of the line; false: none.
bool value_decode(std::string_view line, size_t at, const ValueAsk& ask, DecodedValue* out);

// What to write in place of the line's [start, end) for one of its forms
// typed anew; false with why.
bool value_encode(std::string_view line, const DecodedValue& v, size_t form, std::string_view typed, const ValueAsk& ask, std::string* text, std::string* why);

// ---- a floating-point number by its bits, for every view that has some
// (the hover, bytes, a register's lane, a wave: floatscope.hpp has all of it)

// The formats a value's bits may be in: f16, bf16, f32, f64.
std::vector<NumFormat> value_floats();
// The shortest number that reads back as these bits ("nan", "-inf").
std::string value_float_text(u64 raw, const NumFormat& f);
// What kind it is: "normal", "subnormal", "quiet NaN, payload 0x1".
std::string value_float_kind(u64 raw, const NumFormat& f);
// The hover's rows of it: its parts, and the numbers next to it.
std::vector<ValueRow> value_float_rows(u64 raw, const NumFormat& f);
// A value typed or written: 0x… is its bits, else a number, rounded once.
bool value_float_bits(std::string_view typed, const NumFormat& f, u64* raw, std::string* why);

// The number at a place in a line: bits where it is in hexadecimal, binary
// or Verilog's way, else what it is written as, to be rounded to a format.
struct FloatHere {
    std::string written;  // "0.1" ("": bits)
    u64 raw = 0;
    u32 bits = 0;
    NumFormat format;  // what it is taken to be at first
};
bool value_float_at(std::string_view line, size_t at, bool c_octal, FloatHere* out);

}  // namespace blit

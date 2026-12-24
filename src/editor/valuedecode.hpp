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

}  // namespace blit

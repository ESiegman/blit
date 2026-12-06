#pragma once
// Numbers as they are written in code, and a small calculator (appnumber.cpp):
// a literal read in any base (0x1F, 0b1010, 0o17, 017 in C, 8'hFF in
// Verilog, with ' or _ between digits and C's u and l after), written again
// in another, shown in every base at once; and an expression worked out
// (integers, or floating point once a number in it has a point).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A number literal in a line: where it is, how it is written, its value.
struct NumberLit {
    size_t start = 0, end = 0;  // its bytes in the line
    int base = 10;              // 2, 8, 10, 16
    u64 value = 0;
    bool is_float = false;      // (1.5, 2e3: only shown, never in another base)
    double fvalue = 0;
    std::string width;          // Verilog's size before the ' ("8" in 8'hFF), "" if none
    bool verilog = false;       // written 'h 'd 'b 'o
    std::string suffix;         // C's u, l, ul... after it
};
// The literal at or around byte `at` of the line: false if there is none.
// (`c_octal`: a 0 in front means octal, as in C.)
bool number_at(std::string_view line, size_t at, NumberLit* out, bool c_octal = true);
// The literal written in the next base: 0x10 -> 16 -> 0b10000 -> 0o20 ->
// 0x10 (Verilog's 'h 'd 'b 'o the same way round; in C, octal as 020).
std::string number_next_base(const NumberLit& n, bool c_octal = true);
// What a value is in each base, as signed and unsigned and as a character:
// a line each, for the hover.
std::vector<std::string> number_views(const NumberLit& n);

// A value the calculator works out: an integer (64 bits, wrapping as C's
// unsigned do) or a double.
struct CalcValue {
    bool is_float = false;
    i64 i = 0;
    double f = 0;
};
// The expression worked out: + - * / % ** << >> & | ^ ~ and brackets, the
// numbers in any base number_at reads; false with why if it cannot be.
bool calc_eval(std::string_view expr, CalcValue* out, std::string* why);
// The answer as text: an integer in decimal, hexadecimal and binary (each a
// row: what can be put in), a double as %.17g trimmed.
std::vector<std::string> calc_rows(const CalcValue& v);

}  // namespace blit

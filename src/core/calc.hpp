#pragma once
// Numbers as they are written in code, and a small calculator (appnumber.cpp, calcpage.cpp):
// a literal read in any base (0x1F, 0b1010, 0o17, 017 in C, 8'hFF in
// Verilog, with ' or _ between digits and C's u and l after), written again
// in another, shown in every base at once; and an expression worked out
// (integers, or floating point once a number in it has a point), with the
// usual functions and, for a table of its values, names given to it.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// A number literal in a line: where it is, how it is written, its value.
struct NumberLit {
    size_t start = 0, end = 0;  // its bytes in the line
    int base = 10;              // 2, 8, 10, 16
    u64 value = 0;
    bool too_large = false;     // more than 64 bits: `value` is not it
    bool is_float = false;      // (1.5, 2e3: only shown, never in another base)
    double fvalue = 0;
    std::string width;          // Verilog's size before the ' ("8" in 8'hFF), "" if none
    bool verilog = false;       // written 'h 'd 'b 'o
    std::string suffix;         // C's u, l, ul... after it (Verilog's: what is between the size and the digits, 'h or 'sh)
    size_t first = 0;           // where its digits start, past 0x or 'h
    size_t count = 0;           // how many there are (the ' and _ between them not counted)
    bool upper = false;         // a digit of it in upper case
    bool grouped = false;       // a ' or a _ between them
};
// The literal at or around byte `at` of the line: false if there is none.
// (`c_octal`: a 0 in front means octal, as in C.)
bool number_at(std::string_view line, size_t at, NumberLit* out, bool c_octal = true);
// A word that is a number and nothing else, as the language writes them: C's
// (0x1F, 0b101, 017, 1'000u) or Verilog's (8'hFF, 'b1010_0101, 12; and
// 0x1F). Not a floating-point one, nor one with an x, a z or a ? in it.
// `value` wraps where it has more than 64 bits (too_large).
enum class NumberWay : u8 { kC, kVerilog };
bool number_whole(std::string_view word, NumberWay way, NumberLit* out);
// The value of a digit in any base up to 16 (99: none is).
int number_digit(char c);
// The literal written in the next base: 0x10 -> 16 -> 0b10000 -> 0o20 ->
// 0x10 (Verilog's 'h 'd 'b 'o the same way round; in C, octal as 020).
// "" for a floating-point one, and one of more than 64 bits.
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
// Names an expression may have beside its own (datagen.hpp's i, n and x), and
// how it divides.
struct CalcScope {
    std::vector<std::pair<std::string_view, CalcValue>> names;
    bool exact_divide = false;  // 7 / 2 is 3.5, 8 / 2 still the integer 4 (else as C divides integers: 3)
};
// The expression worked out: + - * / % ** << >> & | ^ ~ and brackets, the
// numbers in any base number_at reads, pi, tau and e, and functions (sin,
// sqrt, min, floor, popcount ... kFunctions, calc.cpp); false with why if it
// cannot be.
bool calc_eval(std::string_view expr, CalcValue* out, std::string* why, const CalcScope* scope = nullptr);
// One operator on two values, and one function on its arguments, as an
// expression has them, for a reader of expressions of its own (calcpage.hpp):
// + - * / % & | ^, '<' for <<, '>' for >> and 'p' for ** (`exact`: as
// CalcScope::exact_divide); false with why if it cannot be.
bool calc_op(char op, const CalcValue& a, const CalcValue& b, bool exact, CalcValue* out, std::string* why);
bool calc_call(const std::string& name, const std::vector<CalcValue>& args, CalcValue* out, std::string* why);
bool calc_function(std::string_view name);  // (whether there is one of that name)
// The answer as text: an integer in decimal, hexadecimal and binary (each a
// row: what can be put in), a double as %.17g trimmed.
std::vector<std::string> calc_rows(const CalcValue& v);

}  // namespace blit

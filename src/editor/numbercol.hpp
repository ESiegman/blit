#pragma once
// Numbers in a column ("Fill the carets with a sequence…", "Add to the
// numbers selected…", "Multiply the numbers selected…", "Sum the numbers
// selected", appcolumns.cpp): each written back the way it was (its base,
// its prefix, zeros in front, capitals, separators, a Verilog width, C's
// suffix). Pure: text in, text out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// How a number is written, but for its value.
struct NumberStyle {
    int base = 10;
    std::string prefix;  // "0x", "0b", "0", "8'h" ...
    std::string suffix;  // C's u, l, f ...
    size_t width = 0;    // digits at least, zeros in front making them up
    bool upper = false;  // 0xAB, not 0xab
    char sep = 0;        // between groups of digits (1'000, 0xffff_0000)
    size_t group = 0;    // the digits in a group
    int decimals = -1;   // digits after the point (-1: an integer, no point)
    bool exponent = false;    // 1e3
    bool bare_point = false;  // .5
    int bits = 0;        // a Verilog literal's size: what does not fit in it is an error (0: none)
    bool operator==(const NumberStyle&) const = default;
};

// A number in a text: where it is (its sign with it, where it has one of its
// own: the 5 in "a - 5" and "3-5" has none), its value, how it is written.
struct ColumnNumber {
    size_t start = 0, end = 0;
    bool negative = false;
    u64 value = 0;       // an integer's, without its sign
    double real = 0;     // a floating-point one's, with it
    bool is_real = false;
    bool too_large = false;  // more than 64 bits
    NumberStyle style;
};

// The numbers in line[from, to), whole ones only: not digits in a name
// (x86), nor what has two points (1.2.3). `c_octal`: 017 is octal, as in C.
std::vector<ColumnNumber> numbers_in(std::string_view line, size_t from, size_t to, bool c_octal);

// An amount to add to each, or to multiply each by, written as the
// calculator takes it (0x10, 1.5, 1<<4, -3): the new text of each number, or
// none with why. Zeros in front of one of a column's hexadecimal or binary
// numbers keep all of them as wide as they are.
bool numbers_changed(const std::vector<ColumnNumber>& numbers, bool multiply, std::string_view amount, std::vector<std::string>* out, std::string* why);

// The sum, a row for each way to write it, first the way the numbers are
// written (hexadecimal if all are): false with why.
bool numbers_sum(const std::vector<ColumnNumber>& numbers, std::vector<std::string>* rows, std::string* why);

// A number of a style with another value: an integer (false with why: it does
// not fit), or a floating-point one with the digits it needs.
bool number_written(const NumberStyle& s, bool negative, u64 value, std::string* out, std::string* why);
std::string number_written(const NumberStyle& s, double value);

// "START [STEP [BASE [WIDTH]]]", with blanks or commas between: the start
// as it is to be written (0x00, 8'h00, 1.5, 001), the step 1 unless given,
// the base 2 to 36 or hex, dec, oct, bin (0x, 0b, 0o: with that prefix; HEX:
// in capitals) if not the start's, the width its digits at least. The first
// `count` numbers of it; none with why if it cannot be read.
bool number_sequence(std::string_view typed, size_t count, std::vector<std::string>* out, std::string* why);

}  // namespace blit

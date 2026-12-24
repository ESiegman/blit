#pragma once
// The engineering scratchpad: a page (a .calc file) where each line is
// worked out, with units. A line is an expression, one given a name
// ("R1 = 4.7 kohm"), or either shown in a unit asked for ("... in mV"); from
// a # or // on it is a comment. Names are those of the lines above, `ans` the
// line before's answer. Units are held to: a voltage and a current do not
// add. What the calculator (calc.hpp) takes, a page takes too, and works out
// the same way, but for 7 / 2, which is 3.5 here.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// An answer, one way of writing it, to be put in a file.
struct CalcForm {
    std::string text;  // "3.3 mV", "0.0033", "0x10"
    std::string note;  // "in V", "hex" ("": as the page shows it)
};
struct CalcLine {
    enum Kind : u8 { kNothing, kAnswer, kWrong } kind = kNothing;
    std::string text;             // the answer as it is shown, or why there is none
    std::string note;             // said after it: the answer in hex, that ^ is xor
    u32 from = 0, to = 0;         // kWrong: the bytes of the line it is about
    std::vector<CalcForm> forms;  // the answer to be put in a file, the one shown first
};
std::vector<CalcLine> calc_page(std::string_view text);  // (one for each of its lines)

bool calc_file(std::string_view path);  // .calc
// Where a line's comment starts (its length: it has none).
size_t calc_comment(std::string_view line);

}  // namespace blit

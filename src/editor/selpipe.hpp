#pragma once
// What "Pipe the selection to…" reads from the text selected (apppipe.cpp):
// its numbers as columns to plot, its hex bytes, and a C struct laid over
// those bytes as lines to read. Pure: text in, data out.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct StructLayout;

// The numbers in the text, as columns: each row a line of numbers apart by
// commas, tabs, semicolons or spaces (the one most lines have), a cell
// alone or "name=value" / "name:value" (then its column is the name's). A
// line of words before the first line of numbers names the columns. Cells
// that are not numbers are left empty (NaN); a column never a number is
// dropped. One line of several numbers (and no names) is one column.
struct PipeNumbers {
    std::vector<std::string> names;          // a column each
    std::vector<std::vector<double>> rows;   // names.size() each, NaN where empty
};
// False, with why, when the text has no numbers, or so many names that the
// rows and columns would not fit in memory (or when it was stopped).
bool pipe_numbers(std::string_view text, PipeNumbers* out, std::string* why, const std::stop_token& stop = {});
// As CSV: the names, then a row a line (an empty cell where NaN).
std::string pipe_numbers_csv(const PipeNumbers& n);

// A number in a cell: decimal (with a sign, a fraction, an exponent), or
// hex after 0x. False if the cell is anything else.
bool pipe_number(std::string_view cell, double* out);

// The bytes the text writes in hex: a hex view's rows ("00000010  7f 45
// ..  |.E..|"), bytes apart by spaces or commas ("de ad be ef",
// "0xde, 0xad"), a C array's ("{ 0x01, 0x02 }"), or runs of digits
// ("DEADBEEF": two digits a byte, in order). False, with why, at a word
// that is not hex.
bool pipe_hex_bytes(std::string_view text, std::string* bytes, std::string* why);

// A struct laid over the bytes from their start, a line a field
// ("+0x0004  u16  ver  2"), after a line naming it; a field past their end
// says so.
std::string pipe_struct_text(const StructLayout& s, std::string_view bytes);

}  // namespace blit

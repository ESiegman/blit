#pragma once
// Lines lined up on a sign or on the matches of a pattern ("Align the lines
// on…", appcolumns.cpp): blanks before it until it is in one column on
// every line that has it. Knows nothing of the window or of patterns: the
// caller says where the marks are.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// A line without its end, and its marks: the bytes [first, second) of each,
// in order. A line with none is left as it is.
struct AlignLine {
    std::string text;
    std::vector<std::pair<size_t, size_t>> marks;
};

// Where `sign` (one character) is in a line. An operator it is part of is
// taken whole ("=" in "+=", "==", "=>"), so that none is ever pulled apart.
std::vector<std::pair<size_t, size_t>> align_marks(std::string_view line, std::string_view sign);

// The lines aligned on their first mark, or on every one (the second with
// the second, and so on). The marks' ends are in one column ("=" under the
// "=" of "+="); a blank is kept before them if any line has one there.
// `sticks` (a comma, a colon): where none has a blank before it, the marks
// stay against what is before them and what follows is lined up instead.
std::vector<std::string> align_lines(const std::vector<AlignLine>& lines, bool every, bool sticks, u32 tab_width);

// The display columns a text takes from column `from`.
u32 text_columns(std::string_view text, u32 tab_width, u32 from = 0);

}  // namespace blit

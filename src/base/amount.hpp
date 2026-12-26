#pragma once
// Amounts as blit writes them everywhere: a size in bytes, how long something
// took, a place on a time axis, how long ago something was, a share as a bar;
// and a number with all it has.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// A size: "512 B", "1.2 KB", "64 KB", "3.4 MB" (a KB is 1024 bytes), to
// `digits` places. A size that is just so many has no more places than it
// needs, so "4 KB" is 4096 bytes and "4.0 KB" is about that.
std::string size_text(u64 bytes, int digits = 1);

// How long something takes, in ns, to three figures: "850 ns", "12.3 µs",
// "4.56 ms", "250 ms", "1.23 s"; from a minute on "2 min 5 s", "3 h 20 min",
// "2 days 4 h". One that is just so long has no needless places either: "2 s".
// (Nothing at all is "0 s".)
std::string time_text(double ns);
// A place on a time axis, or the distance between two: all it has down to a
// thousandth of its unit, and never more than seconds ("-12.5 µs",
// "125.345 s").
std::string moment_text(i64 ns);
// How long ago: "just now" (under a minute, and what is still to come), "5 min
// ago", "3 h ago" (to two days), "2 days ago", then weeks, months and years.
std::string ago_text(i64 seconds);

// A share (0 to 1) as a bar of blocks, to an eighth of a cell; what is left
// of `cells` is filled with `rest` ("": with nothing). Anything at all shows,
// and only all of it fills the bar.
std::string bar_text(double share, int cells, std::string_view rest = " ");
// The block that fills so many eighths of a cell, from below (▁ to █) or from
// the left (▏ to █): 1 to 8.
const char* level_block(int eighths);
const char* left_block(int eighths);

// A number in the fewest digits that read back as the same one (a float's as
// a float: "0.1"); "nan", "inf", "-inf".
std::string shortest_text(double v);
std::string shortest_text(float v);

}  // namespace blit

#pragma once
// A failure's line made general, so that one cause is one group
//
// What many runs say when they fail differs in what says nothing of the
// cause: the numbers, the addresses, the times, the folder a run had. The
// rule that leaves those out is this one, for a regression's jobs
// (svregress.hpp) and for a test run many times (stressrun.hpp) alike.
#include <string>
#include <string_view>

namespace blit {

// The line with its paths, hexadecimal numbers, times and other numbers as
// <path>, <h>, <t> and <n>, its blanks run together; a UVM report without its
// place, time and component (its id and message kept). Two lines are of one
// cause where this is the same.
std::string failure_cause(std::string_view line);

}  // namespace blit

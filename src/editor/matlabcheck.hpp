#pragma once
// blit's own checks of MATLAB and Octave code, made from its text alone
// (matlabcode.hpp's tree), with no MATLAB:
//   - an array that grows each time round a loop (matlabflow.cpp);
//   - one copied without need: find's list of positions made only to index
//     with, the same slice taken again each time round, a copy changed
//     while what it was made from is never read again;
//   - a row and a column taken together, which makes a matrix of every pair
//     (implicit expansion), as far as their sizes can be told (matlabshape.hpp);
//   - parfor loops MATLAB will not run in parallel (matlabparfor.cpp), and
//     GPU arrays taken an element at a time.
// What cannot be told from the text is not reported. A line's %#ok, or
// %#ok<ID>, accepts what is said of it, as it does MATLAB's own messages.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "matlabcode.hpp"

namespace blit {

struct MatlabCheck {
    u32 line = 1, col = 1;
    std::string id;  // AGROW and FNDSB (MATLAB's own names for the same), copy, expand, parfor, gpu
    std::string message;
};

std::vector<MatlabCheck> matlab_checks(std::string_view text);

// What MATLAB's own checker says too, by line (from 1) and message, left
// out: its words are shown, with the fix it wrote.
using MatlabSays = std::vector<std::pair<u32, std::string>>;
std::vector<MatlabCheck> matlab_unsaid(std::vector<MatlabCheck> found, const MatlabSays& said);

// (Its parts, a function of the file at a time.)
void matlab_flow_checks(std::string_view text, const MatSource& file, const MatFunction& fn, std::vector<MatlabCheck>& to);
void matlab_parfor_checks(std::string_view text, const MatFunction& fn, std::vector<MatlabCheck>& to);

}  // namespace blit

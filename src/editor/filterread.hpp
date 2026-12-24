#pragma once
// The filters among a program's variables, as MATLAB (blit_session's
// 'filters' question, matlabsession.cpp) and Python (the helper here) tell
// of them, in the same words: a JSON list, an object a variable that could
// be one or part of one, its numbers as text, every digit kept:
//
//     {"name": "sos", "kind": "sos", "sos": "1 2 1 1 -0.5 0.2 ...", "g": "0.1 1"}
//     {"name": "H", "kind": "tf", "b": "0.1 0.2", "a": "1 -0.5", "fs": "48000"}
//     {"name": "F", "kind": "zpk", "z": "-1 0 -1 0", "p": "0.5 0.1 0.5 -0.1", "k": "0.02"}
//     {"name": "b", "kind": "row", "row": "0.1 0.2 0.1"}
//
// (sos row by row; z and p as real and imaginary parts in turn.) Which rows
// belong together (b and a, a matrix of sections and its g, z, p and k) is
// told by their names, here, for both.
#include <string>
#include <string_view>
#include <vector>

#include "filterquant.hpp"

namespace blit {

struct FilterFound {
    Filter filter;
    std::string of;    // "b, a"
    std::string what;  // "4th order, 2 sections"
};
// The filters in a list, the likeliest first. False: it is no such list.
bool filters_read(std::string text, std::vector<FilterFound>* out);

// The Python helper: `python -c HELPER script OUT PATH`, a script's text on
// its input, runs it as `python PATH` would and lists its variables into
// the file OUT; `... expression OUT` evaluates one, with np and signal
// (SciPy's) there. What the script prints is let go. Status 3: it failed,
// with what it had made until then listed (why is stderr's last line).
std::string_view filter_python();

}  // namespace blit

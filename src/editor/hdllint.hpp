#pragma once
// What an HDL's lint said, read as the Problems tab lists it
// (apphdlcheck.cpp runs the lint): Verilator's, verible-verilog-lint's,
// slang's, svlint's, GHDL's and nvc's lines, each a file, a line and
// column, a message and its code.
#include <string>
#include <vector>

#include "buildscan.hpp"

namespace blit {

// slang's, GHDL's, nvc's (--messages=compact) and svlint's (--oneline)
// lines: file:line:col: error: message [-Wcode], file:line:col:warning:
// message, "Fail: file:line:col rule hint: ...". Where the file is not
// absolute it is in `dir`.
std::vector<BuildProblem> lint_gcc_lines(const std::string& out, const std::string& dir);

// Verilator's lines (`verilator`): %Warning-CODE: file:line:col: message,
// %Error: ...; else verible-verilog-lint's: file:line:col[-col]: message
// [Style: ...] [rule]. Where the file is not absolute it is in `dir`.
std::vector<BuildProblem> lint_lines(const std::string& out, const std::string& dir, bool verilator);

}  // namespace blit

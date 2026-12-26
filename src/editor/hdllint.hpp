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

// Verilator's lint as a line for sh, of a design in the project `root`:
// `options` and `files` as its command line has them. Where it does not find a module, it
// is run again with what an AMD design has it from: the stubs Vivado wrote
// of the project's cores (ip/fifo_0/fifo_0_stub.v beside fifo_0.xci), and
// its primitives (BUFG, MMCME2_BASE) in Vivado's own unisim_comp.v, where
// Vivado is. What it prints says which those are, for lint_vendor.
std::string lint_verilator_sh(const std::string& root, const std::string& options, const std::string& files);
// The first of it alone (what an AMD project's folder has), for another lint.
std::string lint_vendor_sh(const std::string& root);

// What a lint found, without what is not the design's to mend: a module not
// found that is a core of the project's or one of AMD's primitives, and what
// is said of Vivado's own files.
void lint_vendor(const std::string& out, const std::string& dir, std::vector<BuildProblem>* found);
// Whether a module is one of AMD's primitives or its xpm_ macros, by its name.
bool amd_primitive(std::string_view module);

}  // namespace blit

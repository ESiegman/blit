#pragma once
// The commands a compiler's test gives in its RUN lines (lit's: "; RUN: llc
// -mtriple=riscv64 < %s | FileCheck %s"): each run of one of the tools asked
// for, its options without the file, its outputs and lit's own words, so that
// the tool can be run on the file as the test runs it. And LLVM's tools'
// options, which are all written in one way (llc, opt, llvm-mc, llvm-mca).
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ToolRun {
    u32 line = 0, last = 0;          // the lines of the file it is written on (from 1)
    size_t tool = 0;                 // which of the tools asked for
    std::vector<std::string> words;  // the tool by its plain name ("llc"), then its options
    std::string before;              // the program whose output it reads in place of the file ("opt"; "": none)
    bool itself = false;             // it reads the test's own file
    std::string said() const { return "RUN line " + std::to_string(line); }
};
// The runs of these tools, in the file's order. (A tool's version after its
// name, and lit's names for it, %llc_dwarf, are the tool.) What only lit
// knows (a substitution its configuration has) is left out, and so are
// options that have the tool write a file or load a library.
std::vector<ToolRun> tool_runs(std::string_view text, std::span<const std::string_view> tools);
// The one to go by: that written on `line` (from 1; 0: none), else the first
// of the first tool there is a run of, one that reads the file itself before others. Null: none.
const ToolRun* tool_run_for(std::span<const ToolRun> runs, u32 line = 0);

// Options of LLVM's tools, each one word and with one dash: "--mcpu x" is "-mcpu=x", llvm-mc's "-triple=" "-mtriple=".
std::vector<std::string> llvm_options(std::span<const std::string> words);
// An option's name ("-mcpu" of "-mcpu=x", "-O" of "-O3").
std::string_view llvm_option_name(std::string_view word);
// More options put after a tool's own: one it has already takes that one's
// place (they may be given once), but for -mattr=, whose lists add up.
void llvm_options_add(std::vector<std::string>* options, std::span<const std::string> more);
// A run's options for llc to write the assembly with: llc's own, without
// those that make something else of the file or only print; another tool's (opt's), the target alone.
std::vector<std::string> llc_options(const ToolRun& run);

}  // namespace blit

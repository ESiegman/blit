#pragma once
// llvm-mca on an assembly tab's instructions ("Analyze the throughput of
// the selected instructions"): the lines given it (directives, labels and
// comments left out), the target and CPU it models (read from the
// file's compile command: its compiler's target, -mcpu=, -march=, -mtune=;
// this machine's own CPU for a native build), and what its report comes
// to: cycles per iteration (the block's reciprocal throughput), IPC, and
// the bottleneck it found.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "asmsource.hpp"
#include "common.hpp"

namespace blit {

// The instructions among assembly lines, one a line, for llvm-mca's input.
std::string mca_input(std::span<const std::string> lines);

// llvm-mca's options for a compile command's target: -mtriple= (for a
// cross compiler: arm-none-eabi-gcc's Cortex-M, aarch64's, RISC-V's), -mcpu=
// (the command's, else native for this machine's own, else the plain model
// of the target's), -mattr= (a RISC-V -march='s extensions), and Intel syntax
// where the command asks for it. The command may be one of LLVM's own tools
// (llc, llvm-mc, llvm-mca: a test's RUN line), whose options say the same in
// their own way; llvm-mca's others are kept. `why` says when it cannot model
// the target (Xtensa: an ESP32's and ESP32-S3's).
std::vector<std::string> mca_flags(std::span<const std::string> compile, std::string* why);
// The CPU llvm-mca models a target as when none is named and it is not this
// machine's: LLVM's plain one, or where that has no times to model by, a common one that has.
std::string mca_plain_cpu(std::string_view triple);
// The flags for a file on another machine: this one's CPU is not its, so LLVM's
// plain model instead. (Without -mcpu= llvm-mca takes this machine's.)
void mca_elsewhere(std::vector<std::string>* flags);
// The views blit asks for besides, but for those `flags` ask for in their own way.
std::vector<std::string> mca_views(std::span<const std::string> flags);

// An assembly file of its own given to llvm-mca: which of its lines, and for
// what, by the first there is of its RUN line (of llvm-mca, llvm-mc or
// Clang), its compile command and its own text. The options set for the file go over each.
struct McaAsk {
    u32 from = 0, to = 0;  // the lines chosen (from 0); not chosen: the cursor's, and the block it is in (on a RUN line, that one is gone by)
    bool chosen = false;
    std::vector<std::string> compile = {};  // (empty: it has no command)
    std::vector<std::string> extra = {};
    bool far = false;  // (the file is on another machine)
};
struct McaSource {
    AsmPiece piece;                  // what it is given, each line with the file's (asmsource.hpp)
    std::vector<std::string> flags;  // the target and the options
    std::string by;                  // where those are from: "RUN line 1", "its compile command", "read as RISC-V (RV64) for sifive-u74"
    bool guessed = false;            // (from its text alone)
    std::string why;                 // it cannot be given: what to say
};
McaSource mca_source(std::string_view text, const McaAsk& ask);
// What llvm-mca says is wrong, in a line: of its input, with the file's own line (`line`: each of the input's, from 0; empty: not known).
std::string mca_error(std::string_view err, std::span<const u32> line);

struct McaSummary {
    u64 iterations = 0, instructions = 0, cycles = 0, uops = 0;
    double ipc = 0, rthroughput = 0, dispatch = 0;
    std::string cpu;                       // (as its report names it, if it does)
    std::vector<std::string> bottlenecks;  // ("Resource Pressure 34.29%: Zn5FPP1", "Data Dependencies 12.5%")
    bool none = false;                     // ("No resource or data dependency bottlenecks discovered.")
};
bool mca_summary(std::string_view report, McaSummary* out);
// One line of it: "1.05 cycles an iteration (at best 1.00) · IPC 2.86 · bottleneck: Resource Pressure 34.29%: Zn5FPP1".
std::string mca_line(const McaSummary& s);

}  // namespace blit

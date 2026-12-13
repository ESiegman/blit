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

#include "common.hpp"

namespace blit {

// The instructions among assembly lines, one a line, for llvm-mca's input.
std::string mca_input(std::span<const std::string> lines);

// llvm-mca's options for a compile command's target: -mtriple= (for a
// cross compiler: arm-none-eabi-gcc's Cortex-M, aarch64's, RISC-V's), -mcpu=
// (the command's, else native for this machine's own), and Intel syntax
// where the command asks for it. `why` says when it cannot model the
// target (Xtensa: an ESP32's and ESP32-S3's).
std::vector<std::string> mca_flags(std::span<const std::string> compile, std::string* why);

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

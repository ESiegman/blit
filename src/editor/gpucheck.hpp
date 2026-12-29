// The checkers that run a program and watch its GPU kernels' memory and
// threads (compute-sanitizer for CUDA's, AddressSanitizer for HIP's), one
// row each: how a program is known to be one it can check, its checks, and
// the command that runs the program under one. What they report is read
// from the run's output as any sanitizer's is (buildscan.hpp).
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct GpuChecker {
    struct Check {
        std::string_view name, says;  // ("memcheck", "accesses out of bounds, ...")
        std::string_view run;         // what the program's command line goes after
    };
    std::string_view name;   // "compute-sanitizer"
    std::string_view api;    // the kernels it checks ("CUDA": a GpuDebugger's)
    std::string_view ready;  // sh, true where it can be used with the program "$1"
    std::string_view needs;  // what to do where it cannot
    std::string_view find;   // sh before both: where its parts are
    std::string_view setup;  // sh after it, before the command (its environment)
    std::string_view parts;  // sh, true where all it reports with is there too ("": nothing more)
    std::string_view lacks;  // what to do where it is not
    std::vector<Check> checks;
};
const std::vector<GpuChecker>& gpu_checkers();

// sh, run with a program's path ($1) on its machine: which checkers' code
// it has in it, and which can be used, a line each.
std::string gpu_check_probe();
// What the probe said: the checks to choose from (all those that can be
// used, where the program has no vendor's code in it itself: its kernels
// may be in a library), and why there are none ("": there are).
struct GpuCheckRow {
    std::string title;    // "memcheck: accesses out of bounds, ... (compute-sanitizer)"
    std::string name;     // "memcheck"
    std::string command;  // before the program's own
};
std::vector<GpuCheckRow> gpu_check_rows(std::string_view probe, const std::string& machine, std::string* why);

}  // namespace blit

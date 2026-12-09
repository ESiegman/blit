// Coverage-guided fuzzing of RTL (RFUZZ, Laeufer et al., ICCAD 2018), with
// Verilator: a harness for a module, written as C++, that drives its
// inputs from bytes each clock cycle, keeps each input that reaches a
// branch no other did (Verilator's line coverage: if, case and the rest),
// mutates those (bits flipped, bytes changed, the design's own constants
// put in), and stops at the time given. It writes the coverage over time
// (coverage.csv), the corpus's coverage (coverage.dat), the inputs that
// made an assertion fail (crash-N.bin), and the shortest of those again
// with its waves (crash-N.vcd). Pure: the app gives it the module's ports.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct FuzzPort {
    std::string name;
    u32 width = 1;
};

struct FuzzPlan {
    std::string top;
    std::vector<std::string> clocks;  // toggled each cycle
    std::string reset;                // held for the first two cycles, then let go
    bool reset_low = false;           // (active low: rst_n, resetn, areset_n)
    std::vector<FuzzPort> inputs;     // driven from the bytes
    std::vector<std::string> skipped;  // inputs of a type it cannot size (left 0)
    u32 cycles = 32;                  // each input's length
};

// The ports sorted into clocks, a reset and inputs to drive.
FuzzPlan fuzz_plan(const std::string& top, const std::vector<std::pair<std::string, int>>& inputs);

// The design's constants (8'h42, 'd13, 255), for the mutations to put in.
std::vector<u64> fuzz_constants(std::string_view source);

// The harness's C++.
std::string fuzz_harness(const FuzzPlan& p, const std::vector<u64>& constants);

// What it said last: "fuzz: 12 s, 50321 runs, 7 of 11 points, 3 kept, 0 failing" read.
struct FuzzSaid {
    double seconds = 0;
    u64 runs = 0, covered = 0, points = 0, kept = 0, failing = 0;
    bool ok = false;
};
FuzzSaid fuzz_said(std::string_view line);

}  // namespace blit

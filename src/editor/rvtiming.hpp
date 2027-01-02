#pragma once
// What the teaching core's steps (rvcore.hpp) cost in a pipeline of five
// stages: fetch, decode, execute, memory, write back (Patterson and
// Hennessy's). Worked out from the steps alone, after they were taken: what
// guesses the branches changes the cycles, never what the program does.
//
// The model, whole:
//  - one instruction enters a stage at a time, in order
//  - a result goes straight to who needs it (forwarding): an instruction's
//    from the end of execute, a load's from the end of memory; so only one
//    that needs the load just before it waits, one cycle
//  - a branch and jalr are decided in execute, where a wrong guess has thrown
//    two fetches away; a target is worked out in decode, so a taken branch
//    guessed right, and jal, throw one away
//  - a memory access takes a cycle: there are no caches
//  - a custom instruction executes for the cycles its model says
// These are the model's cycles, not those of any chip.
#include <array>
#include <span>
#include <vector>

#include "common.hpp"
#include "rvcore.hpp"

namespace blit {

// What is fetched after a branch until it is decided.
enum class RvPredict : u8 {
    kWait,      // nothing: the fetch waits for it
    kNotTaken,  // always what follows it
    kTaken,     // always its target
    kBackward,  // its target if that is before it (a loop's end)
    kOneBit,    // as it went the last time (at first: not taken)
    kTwoBit,    // by a counter of two bits a branch (at first: weakly not taken)
};
inline constexpr std::array kRvPredicts = {RvPredict::kWait, RvPredict::kNotTaken, RvPredict::kTaken, RvPredict::kBackward, RvPredict::kOneBit, RvPredict::kTwoBit};
const char* rv_predict_words(RvPredict p);

// Where a register read was: in the registers, or on its way there.
struct RvNeed {
    u8 reg = 0;                 // (0: none)
    enum From : u8 { kRegisters, kExecute, kMemory } from = kRegisters;
    i64 step = -1;              // the step that wrote it (-1: none, or a change by hand)
    u32 waited = 0;             // the cycles waited for it
};

// A step's way through: the cycle (from 1) it enters each stage in.
struct RvSlot {
    u64 fetch = 0, decode = 0, execute = 0, memory = 0, write = 0;  // (0: a change by hand, in none)
    u32 thrown = 0;             // the fetches before it that came to nothing
    u32 data = 0, control = 0, busy = 0;  // the cycles lost by it: a wait for a value, for where to go on, for an instruction that takes long
    bool guessed = false, guess = false, wrong = false;  // a branch's: taken, it was guessed
    std::array<RvNeed, 4> needs{};
};

struct RvTiming {
    std::vector<RvSlot> slots;  // one a step
    u64 steps = 0, cycles = 0;  // (instructions; cycles == steps + 4 + data + control + busy)
    u64 data = 0, control = 0, busy = 0;
    u32 branches = 0, wrong = 0;
};
RvTiming rv_time(std::span<const RvStep> steps, RvPredict predict);

}  // namespace blit

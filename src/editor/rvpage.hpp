#pragma once
// The teaching core (rvcore.hpp) as a tab's text: the instructions about the
// one that is next, the registers, the steps taken with the pipeline's stage
// each was in cycle by cycle (rvtiming.hpp), the stack, the memory, and what
// the last step did, needed and waited for. In two columns where there is
// room, else one under the other; each pane as tall at every step, so that
// nothing moves as it is stepped. Pure: a core in, text and places out.
#include <string>
#include <vector>

#include "common.hpp"
#include "rvcore.hpp"
#include "rvtiming.hpp"

namespace blit {

inline constexpr u32 kRvWide = 122;  // the cells two columns take

struct RvView {
    std::string name;              // whose program it is ("sum.s")
    RvPredict predict = RvPredict::kTwoBit;
    u32 memory = kRvData;          // where the memory pane begins
    bool wide = true;
    std::string note;              // said under the heading ("": nothing to say)
};

struct RvPage {
    // What a place of the page is of.
    struct Spot {
        enum Of : u8 { kInsn, kRegister, kWord, kStep } of = kInsn;
        u32 line = 0, from = 0, to = 0;  // its line (from 0) and its bytes there
        u32 value = 0;                   // the instruction's or the word's address, the register's number, or the step's
    };
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;  // viewtext.hpp's, and kChanged
    std::vector<Spot> spots;
    static constexpr u8 kPlain = 0, kHere = 3, kQuiet = 4, kBad = 5, kChanged = 6;
    const Spot* at(u32 line, u32 byte) const;  // (null: none there)
};

// The memory pane moved to have what the last step loaded or stored in it,
// where neither it nor the stack's pane does.
u32 rv_memory_follow(const RvCore& core, u32 from);
RvPage rv_page(const RvCore& core, const RvTiming& timing, const RvView& view);

// The program that did not assemble: what is wrong at which line.
RvPage rv_faults_page(const RvProgram& p, const std::string& name);

// A program to begin with, where there is none: a loop, a load, a store and a call.
extern const char* const kRvExample;

}  // namespace blit

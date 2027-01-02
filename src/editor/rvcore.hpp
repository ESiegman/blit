#pragma once
// A small RISC-V processor to step through: RV32I's architecture in software
// (its registers, its program counter, 64 KB of memory), one instruction at
// a time, each step kept so that it can be gone back over, and its state
// changed by hand at any of them. Deterministic: the same program and the
// same changes give the same steps. It is a model alone: it reaches no
// board, probe, file or program, and a call to an operating system halts it.
// What the steps cost in a pipeline is worked out apart (rvtiming.hpp), so
// no choice there can change what a program does.
//
// The model is pinned by kRvModel: a change to what it does, or to
// rvtiming.hpp's rules, is a new number.
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "rvasm.hpp"

namespace blit {

class InsnBook;
struct CustomInsn;

inline constexpr std::string_view kRvModel = "RV32I teaching core, model 1";
inline constexpr size_t kRvMostSteps = 100'000;  // (kept: a run stops there)

// One step: an instruction run, or a change made by hand.
struct RvStep {
    enum Kind : u8 { kPlain, kLoad, kStore, kBranch, kJump, kJumpTo, kByHand };
    Kind kind = kPlain;
    bool taken = false;      // (a branch)
    bool backward = false;   // (and its target is before it)
    bool custom = false;     // (by a model of the project's)
    u8 size = 0;             // the bytes it loaded or stored (0: none)
    u8 wrote = 0;            // the register it wrote (0: none)
    std::array<u8, 4> reads{};  // the registers it read (0: none, or x0)
    u32 pc = 0, word = 0, next = 0;
    u32 was = 0, now = 0;    // the register's value
    u32 addr = 0, mem_was = 0, mem_now = 0;
    u32 cycles = 1;          // the cycles it computes for
};

class RvCore {
public:
    enum Stop : u8 {
        kGoing,
        kEnded,   // the program is over: it returned, or stays where it is, or asked for its environment
        kHalted,  // it cannot go on: no such instruction, no such memory
    };

    // A program put in, and the core as it is before its first step; the
    // project's instructions (null: none), of which those with a model run.
    void load(RvProgram program, std::shared_ptr<const InsnBook> book);
    // As load() left it: the registers, the memory, the steps.
    void reset();

    // The next instruction run (or, gone back, the step that was next taken
    // again). False: it did not, and stop() and why() say why.
    bool step();
    bool back();          // false: at the start
    void seek(size_t n);  // to after the first n of the steps there are
    // On until it stops, or the next instruction is at `until` (after one step at least).
    void run(const u32* until = nullptr);

    // Changed by hand, a step like the others (the steps gone back over are
    // given up). False with why, and nothing changed.
    bool set_register(u32 n, u32 value, std::string* why);
    bool set_word(u32 addr, u32 value, std::string* why);
    bool set_pc(u32 at, std::string* why);
    // The same as it is typed: "a0 = 5", "0x4000 = -1", "total = 7", "pc = loop".
    bool set(std::string_view typed, std::string* why);

    u32 reg(u32 n) const { return regs_[n & 31]; }
    u32 pc() const { return pc_; }
    u32 word(u32 addr) const;  // the four bytes at it (0 past the end)
    u8 byte(u32 addr) const { return addr < kRvMemory ? static_cast<u8>(memory_[addr]) : u8{0}; }
    const RvProgram& program() const { return program_; }
    Stop stop() const { return stop_; }
    const std::string& why() const { return why_; }

    const std::vector<RvStep>& steps() const { return steps_; }
    size_t at() const { return at_; }  // how many of them have been taken

    // A word as the program's text has it ("fir.step a0, a1, a2").
    std::string text(u32 word, u32 pc) const;
    const CustomInsn* custom(u32 word) const;  // (null: it is RV32I's, or none of the project's)

private:
    bool make(RvStep* s);  // what the next instruction does, worked out (false: it stops)
    bool stops(Stop how, std::string why);
    bool model(const CustomInsn& c, RvStep* s);
    bool access(u32 addr, u32 size, const char* what);
    void take(const RvStep& s, bool forward);
    void by_hand(RvStep s);
    void poke(u32 addr, u32 size, u32 value);

    RvProgram program_;
    std::shared_ptr<const InsnBook> book_;
    std::array<u32, 32> regs_{};
    u32 pc_ = 0;
    std::string memory_ = std::string(kRvMemory, '\0');
    std::vector<RvStep> steps_;
    size_t at_ = 0;
    Stop stop_ = kGoing;
    std::string why_;
};

}  // namespace blit

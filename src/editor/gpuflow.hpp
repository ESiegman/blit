#pragma once
// What a GPU kernel's threads do together, worked out from its code alone,
// with nothing run: where threads that go in step part (a branch whose
// condition differs between them), which barriers some of them may never
// reach, so that the others wait for ever, and which source line needed so
// many registers that values were put in memory (spills).
//
// The work is the same for every vendor: the listing (gpucode.hpp's text) is
// cut into functions and blocks, each value followed from where threads
// first differ (their own number, an atomic's answer) to the conditions
// that read it, and each barrier looked at for a branch that can go round
// it. What one instruction does is its vendor's to say (GpuFlow::step):
// gpuamdflow.cpp for AMD's ISA, gpunvidiaflow.cpp for NVIDIA's SASS and PTX.
// To add a vendor: such a function, its words, and `.flow` in its BLIT_GPU.
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "gpucode.hpp"

namespace blit {

// How alike a value is among the threads that wait for each other at a
// barrier: one value for all of them, one for each of the hardware's groups
// that go in step (a warp, a wave), or each thread its own.
enum class GpuSpread : u8 { kSame = 0, kByWarp = 1, kByThread = 2 };

// What one instruction does, as far as this needs it. Registers go by names
// of the adapter's choice, one name for each that can be set alone ("v3",
// "vcc"); memory with a fixed place on a thread's stack is one too ("m:16").
struct GpuStep {
    enum Kind : u8 {
        kPlain,
        kBranch,   // to one of `targets`, by what `reads` has, or (`either`) on to the next
        kEnd,      // the thread is done
        kReturn,   // a function's
        kCall,     // of `targets`' first ("": not known), then on to the next
        kBarrier,  // every thread of the group waits for the others here
    };
    // Where the hardware has one program counter for several threads and a
    // mask of those it runs for: what the instruction does to that mask.
    enum Mask : u8 {
        kNone,
        kKeep,    // copies it to `sets`
        kNarrow,  // fewer threads from here on, by `reads` (the mask before kept in `sets`, if not already)
        kWiden,   // those put back that `reads` has
        kSwap,    // both: the others' turn (an else)
    };
    Kind kind = kPlain;
    Mask mask = kNone;
    bool on_mask = false;  // a branch taken where no thread is left (or some is): it parts those the mask was narrowed by
    bool either = false;   // a branch that may go on to the next instruction
    bool maybe = false;    // done only where `test` holds (a predicate)
    bool inverted = false; // (where it does not)
    std::string test;
    std::vector<std::string> targets;  // labels as the listing has them; a function's name
    std::vector<std::string> sets, reads;
    std::optional<std::pair<size_t, size_t>> second;  // (two instructions in one: where in `sets` and `reads` the second one's begin)
    bool keeps = false;    // what it sets is partly what was there
    GpuSpread makes = GpuSpread::kSame;    // the least its result differs, whatever it reads
    GpuSpread at_most = GpuSpread::kByThread;  // and the most (a value read from one lane for all)
    std::string why;       // what makes it differ: "threadIdx.x"
    bool memory = false;   // it reads memory (what it reads differs where the address does)
    std::vector<std::pair<std::string, std::string>> gives;  // a call's: the function's name for what it is given, and the caller's
    std::vector<std::string> answers;  // and where a function answers, for one that is not known
    std::string named;     // a function whose address it makes, for a call later on
    bool here = false;     // it reads the program counter: the next instruction's address, a program's way to such an address
    std::optional<i64> beyond;  // and adds this to it
    // (In a program a branch's target has no label: "_Z4pickfi+0x4c", where a disassembler says so.)
    // A register put in memory for want of registers, or read back.
    enum Spill : u8 { kNoSpill, kStore, kLoad };
    Spill spill = kNoSpill;
    bool said = false;     // (the compiler said so; else it only looks like one)
    u32 bytes = 0;
    bool frame = false;    // it uses the thread's stack in a way that is no fixed place
};

struct GpuFlow {
    GpuStep (*step)(std::string_view insn, size_t form);
    // What a kernel is started with that differs between its threads: registers, and in words.
    std::vector<std::string> entry;
    std::string entry_why;
    // The registers counted when too few are the matter: how their names start, what they are
    // called, and the counts (gpucode.hpp's) that say how many there are and were spilled ("" none).
    struct Bank {
        std::string prefix, name, count, spilled;
    };
    std::vector<Bank> banks;
    std::string thread, warp, group;  // its words for them: "thread", "warp", "block"
};

// A place in the sources a finding is of.
struct GpuSource {
    std::string file;  // as the listing names it ("": the file compiled)
    u32 line = 0;      // (0: not known)
    bool operator==(const GpuSource&) const = default;
};

struct GpuFinding {
    enum Kind : u8 { kBarrier, kSpill, kDivergent };
    Kind kind = kDivergent;
    // A barrier: some threads go on without it (an error), or have ended
    // without it or wait at another one (a warning). Registers put in
    // memory: more were wanted than there are (else they were free).
    bool sure = false;
    bool loop = false;     // threads that part by how often they go round one
    std::string function;  // the kernel's (or function's) name, as the listing has it
    size_t row = 0;        // the listing's line
    GpuSource place;
    std::string text;      // a sentence or two
    std::string label;     // a few words, for the end of the line
    struct Note {
        GpuSource place;
        size_t row = 0;
        std::string text;
        std::string label;  // ("": not shown at the line)
    };
    std::vector<Note> notes;
};
struct GpuChecked {
    std::vector<GpuFinding> findings;
    // The kernels whose threads cannot be followed: compiled without
    // optimization, their variables are all in memory.
    std::vector<std::string> unfollowed;
};
// What there is to say of a listing, the surest of each kind first, then by
// line; the same thing of the same source line said once. `places`: its lines' (LinePlaces,
// of a file compiled), before they are settled. `source`: the file compiled
// ("": a program).
GpuChecked gpu_check_code(const GpuListing& l, const GpuVendor& v, size_t form, std::string_view source);

// An instruction's operands: what is between its commas, those in brackets left whole.
std::vector<std::string_view> gpu_operands(std::string_view s);
// The adapters', named in their vendors' BLIT_GPU.
extern const GpuFlow kAmdFlow, kNvidiaFlow;

}  // namespace blit

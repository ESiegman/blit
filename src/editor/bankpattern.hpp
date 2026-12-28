#pragma once
// A GPU memory access worked out from its index, with nothing run: which
// lane of a warp (NVIDIA), a wavefront (AMD) or a sub-group (Intel) reads
// or writes which address, so how far each lane is from the one before it
// (the stride), and what that costs:
//
// - shared memory (LDS, SLM) is split into banks, each of which gives one
//   4-byte word a pass: lanes that want different words of one bank wait
//   for one another (a bank conflict);
// - global memory is read in cache lines: lanes far apart touch more of
//   them than their bytes fill.
//
// A GPU is a row of gpu_banks(): its lanes, its cache line, its banks and
// which lanes it serves in one pass for each size of access. A conflict is
// counted as AMD's SQ_LDS_BANK_CONFLICT and Omniprobe (omniprobe.hpp)
// count it, and Nsight Compute's shared "excessive" wavefronts: the passes
// after the first that each such group of lanes needs.
//
// Pure: typed or taken from the code at the cursor (access_at), shown by
// appgpukit.cpp ("Work out a GPU memory access…").
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

enum class BankOp : u8 { kRead, kWrite, kAtomic, kSwap };  // (kSwap: an atomic compare and swap)

// The lanes served together, as ranges [first, past the last).
using LaneSet = std::vector<std::pair<int, int>>;
// For accesses of up to `bytes` a lane, one of these kinds: the banks they
// are spread over and the lanes of each pass.
struct BankRule {
    int bytes = 4;
    u8 ops = 0;  // (a bit for each BankOp, and for atomics on floats)
    int banks = 32;
    std::vector<LaneSet> passes;  // (none: such accesses are not worked out)
    int align = 1;                // where every lane's address is a multiple of this (of a GPU's rules, the one that asks for the most and gets it)
    bool by_word = false;         // each pass takes one word of every lane, then the next word
};

struct GpuBanks {
    const char* name;    // what is typed: "nvidia", "cdna3"
    const char* title;   // "NVIDIA"
    const char* also;    // the other names it answers to, one space between: a prefix each ("cdna1 mi1"); an AMD architecture's row is amdgpus.cpp's to say
    const char* lanes_are;   // "warp"
    const char* shared_is;   // "shared memory"
    int lanes;           // in one of those
    int line;            // a cache line's bytes
    int sector;          // the least of it that is fetched (the line, where all of it is)
    const char* known;   // where its figures are from
    std::vector<BankRule> rules;  // (none: how its shared memory serves lanes is not published)
};
const std::vector<GpuBanks>& gpu_banks();
// By a name or an architecture's ("nvidia", "gfx942:xnack-", "intel"); nullptr: none.
const GpuBanks* gpu_banks_of(std::string_view name);

struct AccessAsk {
    std::string gpu = "nvidia";
    bool shared = true;
    std::string type = "float";  // or its bytes, "12"
    std::string index;           // in x, y, z (the thread in its block), and names given values
    u32 block[3] = {256, 1, 1};
    u64 base = 0;                // the array's first byte, from a whole line's start
    BankOp op = BankOp::kRead;
    std::vector<std::pair<std::string, i64>> names;  // ("N=1024")
};
// "nvidia shared float[x * 32] block=256 read N=1024": what is typed. The
// index may be written as the languages write it (threadIdx.x,
// get_local_id(0), gl_LocalInvocationID.y). False and why where it cannot be read.
bool read_access_ask(std::string_view line, AccessAsk* out, std::string* why);
std::string access_ask_text(const AccessAsk& q);

// The access at a byte of a file: the innermost subscript there (else the
// line's first), its array's type and memory from the array's declaration,
// the names in its index followed to where they are set. What the file
// does not say is given as NAME=? for the person to fill in. "" where there
// is no subscript.
std::string access_at(std::string_view text, size_t at, std::string_view gpu);

struct BankCost {
    std::string why;         // (not worked out: what is wrong)
    u32 bytes = 0;           // a lane's
    u32 lanes = 0;           // a warp's
    u32 warps = 0;           // the block's
    bool even = false;       // every lane is `stride` elements after the one before it, in every warp
    i64 stride = 0;
    // Shared memory's:
    u64 passes = 0, least = 0;  // all the warps', and what they would be with no conflict
    u64 conflicts = 0;          // passes - least
    u32 each = 0;               // the least a full warp takes
    u32 worst = 0;              // the most conflicts of one warp
    std::vector<u32> in_bank;   // the lanes of the worst warp that want each bank
    // Global memory's:
    u64 used = 0, needed = 0;   // cache lines
    u64 sectors = 0, sectors_needed = 0;
    std::vector<i64> first;     // the first warp's lanes: each one's element
};
BankCost access_cost(const AccessAsk& q);

// The page: what it costs, why, what would cost less (each change worked
// out the same way), and what other strides cost on this GPU.
std::string access_text(const AccessAsk& q);

}  // namespace blit

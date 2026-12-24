#pragma once
// One look at a machine: its CPUs (busy, each core and in all, since the
// look before), memory, swap, load, and the processes using most CPU and
// most memory. /proc on Linux, the Mach and libproc calls on macOS, the
// NT ones in the Windows agent (src/agent/windows/machine.cpp). Built
// into blit (this machine's) and into the agent (another's: kSample,
// protocol.hpp), so it knows nothing of either: plain POSIX and the
// system's own calls.
//
// What is busy is measured since the last look in this process (the
// first: over a tenth of a second, taken then), so the agent answers each
// kSample with what happened since the one before.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct MachineProc {
    i32 pid = 0;
    std::string user, command;  // its program's name, and its arguments where they can be read
    double cpu = 0;             // percent of one core, since the last look
    u64 rss = 0;                // bytes resident
};

struct MachineSample {
    double cpu = 0;               // percent of all the cores, since the last look
    std::vector<double> cores;    // each core's percent
    u64 mem_total = 0, mem_used = 0, mem_cached = 0;  // bytes (used: not free, not cache)
    u64 swap_total = 0, swap_used = 0;
    double load[3] = {0, 0, 0};   // 1, 5 and 15 minutes (below 0: Windows, which has no such figure)
    std::vector<MachineProc> by_cpu, by_mem;  // the most of each, most first
    u32 procs = 0;                // how many there are
};

// A look now, the `most` processes of each kind. False, with why, where the
// system's figures cannot be read.
bool machine_sample(u32 most, MachineSample* out, std::string* why);

// As kSample sends one, and back.
std::string machine_sample_encode(const MachineSample& s);
bool machine_sample_decode(std::string_view bytes, MachineSample* out);

}  // namespace blit

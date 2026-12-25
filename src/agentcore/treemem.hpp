#pragma once
// The memory a program and all it has started use together, now and at most:
// what a kernel's keeper measures each cell with (kernelkeep.hpp). Looked
// at from outside, so it is the same for every language's kernel. On Linux
// from /proc, on macOS from libproc (its "footprint", as Activity Monitor
// says it); elsewhere nothing is known.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class TreeMemory {
public:
    // (`keeper`: this process started it, and has what those it started left behind.)
    explicit TreeMemory(i64 pid = 0, bool keeper = false) : root_(pid), keeper_(keeper) {}

    // The bytes they use now (0: not known). Memory shared among several of
    // them (a program's workers, forked from it) is counted once.
    u64 now();
    // From here on, the most they use: begin(), look() now and then, and
    // most() at the end. A peak shorter than the time between two looks is
    // still seen where the system keeps it for a program (Linux does, and
    // macOS where the program never used as much before).
    void begin();
    void look();
    u64 most();

private:
    std::vector<i64> tree() const;
    i64 root_ = 0;
    bool keeper_ = false;
    u64 seen_ = 0;               // the most a look has seen
    i64 main_ = 0;               // the largest of them as begin() saw them,
    u64 main_was_ = 0, all_was_ = 0;  // what it used then, and they all did,
    u64 main_high_ = 0;          // and the most it had used till then
};

// One line's bytes of a /proc file ("VmHWM:	  123 kB"): `name` with its
// colon; 0: it is not there.
u64 proc_kb_line(std::string_view text, std::string_view name);

}  // namespace blit

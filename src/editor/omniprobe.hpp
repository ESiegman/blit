// Omniprobe's memory analysis (AMD Research's omniprobe, -a MemoryAnalysis
// -t json): each kernel dispatch's memory accesses, by source line, with
// the cache lines a global access used against the ones it needed (an
// access not coalesced) and the bank conflicts of an LDS access. Read
// into findings (one per line that wastes something), and a report.
// Pure: the app runs omniprobe and shows them.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct OpAccess {
    std::string file;
    u32 line = 0, col = 0;
    std::string space;   // "global", "lds"
    std::string type;    // "read", "write"
    u64 runs = 0;        // execution_count
    u32 bytes = 0;       // isa_bytes
    std::string isa;     // the instruction ("global_load_dword")
    u64 needed = 0, used = 0, excess = 0;  // cache lines (global)
    u64 conflicts = 0;   // bank conflicts (LDS)
};

struct OpDispatch {
    std::string kernel;  // as Omniprobe names it ("strided_kernel(int*, unsigned long) [clone .kd]")
    u64 id = 0;          // dispatch_id
    std::vector<OpAccess> accesses;
    // Accesses it ran and says nothing of (a wave's each): with no line of
    // their own (a program built without -g has them all here), and through
    // pointers whose lanes were in several memories at once.
    u64 unplaced = 0, mixed = 0;
};

struct OpFinding {
    std::string kernel;  // its name, without " [clone .kd]"
    OpAccess a;
    std::string message;  // in words, for the Problems tab
};

struct OpReport {
    std::vector<OpDispatch> dispatches;
    std::string arch;           // gpu_info.architecture
    u32 line_bytes = 0;         // gpu_info.cache_line_size
    std::vector<OpFinding> findings;  // the worst first
    u64 unplaced = 0, mixed = 0;  // every dispatch's
    std::string error;          // why it could not be read
};

// Omniprobe's JSON (a list of dispatches) read, and its findings made: a
// global access using more cache lines than it needs, an LDS access with
// bank conflicts. The same line in several dispatches of a kernel is one
// finding, its numbers summed.
OpReport omniprobe_read(std::string_view json);

// The kernel's name as written: Omniprobe's without its " [clone .kd]".
std::string omniprobe_kernel(std::string_view name);

// The report as Markdown: the findings, each linked to its line (a
// relative path taken from dir), then each dispatch's accesses.
std::string omniprobe_report(const OpReport& r, const std::string& dir);

}  // namespace blit

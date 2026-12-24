#pragma once
// Where in the source an Nsight Compute report's kernel spent its time. The
// report has a value for each instruction, by its address (the samples taken
// there, those by why the warp was waiting, how often it ran), and the
// kernel's own program (a cubin: an ELF), whose line table says which line
// each instruction came from when it was compiled with -lineinfo. Added up
// by line here, the most sampled first.
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"
#include "compute.hpp"
#include "elf.hpp"

namespace blit {

// A kernel's instructions: from `at` (its offset in the kernel) to the next
// one's, those of a line of a file (line 0: of none).
struct NcuLines {
    struct Row {
        u64 at = 0;
        u32 file = 0, line = 0;
    };
    std::vector<std::string> files;
    std::vector<Row> rows;
};
NcuLines ncu_lines(const Elf& cubin, const std::string& function);

// Metrics' values by instruction: each address and what was counted there.
using NcuCounts = std::unordered_map<std::string, std::vector<std::pair<u64, double>>>;
bool ncu_by_line(std::string_view metric);  // whether it is one of those added up here

// A note for each of the lines with the most samples (or, with no samples,
// instructions run), `most` at most; the kernel's code begins at `base`.
std::vector<ComputeNote> ncu_source_notes(const NcuCounts& counts, u64 base, const NcuLines& lines, size_t most = 20);

}  // namespace blit

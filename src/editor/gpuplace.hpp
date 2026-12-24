#pragma once
// Where in the program something a trace says of a GPU's memory came from
// (gpuuse.hpp): the call that allocated a block or asked for a copy, by its
// correlation id, or where the trace keeps none, by the thread and the time;
// its source place if the trace has it; and what it was in, the marked
// range (ROCTx, NVTX) and the calls around it. For gpumemory.hpp and
// gpucopies.hpp, and how both write sizes and times.
#include <string>
#include <string_view>
#include <unordered_map>

#include "gpuuse.hpp"

namespace blit {

struct GpuPlace {
    i64 span = -1;     // the call's in the index
    std::string call;  // "hipMalloc" ("": not known)
    std::string file;
    u32 line = 0;
    std::string in;    // "epoch 3 › load_batch", the outermost first ("": in nothing)
};

class GpuPlaces {
public:
    GpuPlaces(const TraceIndex& ix, const GpuUse& use);
    // (corr 0 and track -1: not known; t from the trace's start.)
    GpuPlace of(u64 corr, i32 track, u64 t) const;
    i64 call(u64 corr) const;  // the span that asked for it, on a thread; -1 none

private:
    const TraceIndex& ix_;
    const GpuUse& use_;
    std::unordered_map<u64, u32> calls_;
};

// A name with the numbers that stand by themselves as "#": "epoch 3" and
// "epoch 4" are one place in the program.
std::string gpu_same_name(const std::string& name);

std::string gpu_bytes(u64 n);  // "4.0 MiB"
std::string gpu_time(u64 ns);  // "1.25 ms"

// A paragraph of a page in lines of at most 84 characters, broken between words (a page's tab is as wide as its lines).
std::string gpu_lines(std::string_view text);

}  // namespace blit

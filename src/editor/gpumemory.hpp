#pragma once
// A GPU's memory over a trace, from what any reader kept of it (gpuuse.hpp):
// for each GPU and process, how much was in use and when it was the most,
// the holes left between blocks as others were freed (fragmentation), what
// keeps growing and what was never freed, with the call that allocated it.
// Its memory at one time is a heap as heapmap.hpp has it, so the same map
// shows it. Pure; shown by src/app/apptrace.cpp ("Show the trace's GPU
// memory") and appheapmap.cpp ("Show the GPU's memory at the trace's
// cursor as a map").
//
// A hole is a stretch of addresses that held a block before and holds none
// now, with blocks still held on both sides of it: what an allocator that
// keeps its memory can fill only with something smaller. Addresses never
// handed out are not counted.
#include <string>
#include <utility>
#include <vector>

#include "diagrampage.hpp"
#include "gpuplace.hpp"
#include "heapmap.hpp"

namespace blit {

// Its holes at one time (ns from the trace's start).
struct GpuHoles {
    u64 t = 0, held = 0, free = 0, largest = 0;
    size_t count = 0;
};

struct GpuPoolStory {
    u64 allocations = 0, frees = 0;
    u64 peak = 0, peak_t = 0;
    u64 left = 0, blocks_left = 0;                 // at the trace's end
    std::vector<std::pair<u64, u64>> in_use;       // (time, bytes), thinned where there are many; each held until the next
    std::vector<GpuHoles> holes;                   // at up to so many times
    GpuHoles worst;                                // the most free outside the largest hole
    u32 gap = 0;                                   // so many bytes or fewer between two blocks are the allocator's own
    std::vector<HeapGroup> groups;                 // who allocated: what each holds at the end, and whether it only grew
    std::vector<std::string> callers;              // each of those: the call, and what it was in
};

struct GpuMemory {
    std::vector<GpuPoolStory> pools;  // as GpuUse::pools
    std::vector<u32> group;           // each event's (its pool's groups)
};
// (The index finished, the use settled.)
GpuMemory gpu_memory(const TraceIndex& ix, const GpuUse& use);

// One pool as it was at a time (ns from the start), arranged: a map's.
HeapView gpu_heap_at(const TraceIndex& ix, const GpuUse& use, const GpuMemory& m, u32 pool, u64 t);

// The page: a plot for each pool, and as its details (Markdown) the
// peaks, what keeps growing and what was never freed.
DiagramPage gpu_memory_page(const TraceIndex& ix, const GpuUse& use, const GpuMemory& m, const std::string& name);

}  // namespace blit

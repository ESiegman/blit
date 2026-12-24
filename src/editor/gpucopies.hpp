#pragma once
// The copies between a GPU and its host that ran with the GPU's kernels
// waiting, and could have run beside them: a GPU copies with engines of its
// own, in both directions at once, while it computes. From any trace that
// has copies and kernels (gpuuse.hpp).
//
// A copy to the GPU could have run beside the kernels before it (the next
// step's data, brought over while this step runs), one from it beside those
// after it. Copies in a row with no kernel between them are taken together,
// and what they could save is the least of the time they took alone and the
// time of those kernels: at most, then, since only the program knows which
// data the kernels still need. Pure; shown by src/app/apptrace.cpp ("Show
// the trace's copies that could overlap with work").
#include <string>
#include <vector>

#include "gpuplace.hpp"

namespace blit {

// Why a copy ran alone.
enum class CopyWhy : u8 {
    kWaits,     // the call returns only once it is done
    kPageable,  // the host's memory is not pinned: the driver copies it in pieces, and waits
    kStream,    // the kernels were queued behind it, in its own stream
    kQueued,    // they were launched, and waited for it
    kLate,      // nothing was launched before it was over
    kNoCall,    // the trace does not have the call
};
const char* copy_why(CopyWhy w);   // in a table: "the call waits for it"
const char* copy_cure(CopyWhy w);  // what to do, a sentence or two

// Copies of one place in the program that ran alone for one reason.
struct CopyGroup {
    u32 device = 0;
    GpuUse::Way way = GpuUse::Way::kIn;
    CopyWhy why = CopyWhy::kNoCall;
    GpuPlace place;             // of the longest of them
    u64 count = 0, bytes = 0;
    u64 alone = 0, saved = 0;   // ns with no kernel running; what overlapping could save, at most
    i64 longest = -1;           // the span of the longest one
};
struct CopyDevice {
    u64 copies = 0, bytes = 0, time = 0;  // (the copies' own times, added up)
    u64 beside = 0;                       // of it with a kernel running
    u64 kernels = 0, span = 0;            // the time a kernel ran; from the first kernel or copy to the last
    u64 saved = 0;
    u64 nothing = 0;                      // copies alone that had no kernel to run beside
};
struct CopyReport {
    std::vector<CopyDevice> devices;  // as GpuUse::devices
    std::vector<CopyGroup> groups;    // what could be saved the most first
};
CopyReport gpu_copies(const TraceIndex& ix, const GpuUse& use);

// A group in a line ("Host to GPU: hipMemcpy, 12 copies, up to 3.1 ms"), and the page.
std::string copy_group_words(const GpuUse& use, const CopyGroup& g);
std::string gpu_copies_page(const GpuUse& use, const CopyReport& r, const std::string& name);

}  // namespace blit

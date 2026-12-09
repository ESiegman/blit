#pragma once

// ESP-IDF's heap tracing, read (appheaptrace.cpp): the dump that
// heap_trace_dump() prints to the console in standalone mode, "====== Heap
// Trace: N records (M capacity) ======" then a record a line ("6 bytes (@
// 0x3ffaf214, Internal) allocated CPU 0 ccount 0x2e9b7384 caller
// 0x400d276d:0x400d27c1", ESP-IDF 5's; 4's has no capabilities), "freed by
// 0x...:0x..." under it in HEAP_TRACE_ALL mode, and its summary (mode,
// bytes leaked, the counts). The records are put together by call site
// (the first caller, outside the heap's own functions once their names are
// known), for a page and the quickfix list.

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HeapRecord {
    u64 bytes = 0, addr = 0;
    std::string caps;  // "Internal", "PSRAM" ("" before ESP-IDF 5)
    int cpu = 0;
    u32 ccount = 0;
    std::vector<u64> callers, freed_by;
    bool freed = false;
};

struct HeapTrace {
    bool found = false;
    u32 records = 0, capacity = 0;
    std::vector<HeapRecord> list;
    std::string mode;        // "Heap Trace Leaks", "Heap Trace All"
    u64 leaked_bytes = 0, leaked_allocs = 0, total_allocs = 0, total_frees = 0, high_water = 0;
    bool overflowed = false;  // (the records' capacity filled: some went unrecorded)
};
// The last dump in the text (a serial monitor's), or found false.
HeapTrace heap_trace_read(std::string_view text);

// The records by call site: `site` gives an address's place ("" when not
// known), `skip` says an address is in the heap's own code (its callers
// looked past it).
struct HeapSite {
    u64 addr = 0;           // the call site
    std::string where;      // its function and place, as `site` gave it
    u64 allocs = 0, bytes = 0, live = 0, live_bytes = 0;  // (live: not freed in the trace)
    std::vector<u64> chain;  // an example's callers, from the site out
};
std::vector<HeapSite> heap_sites(const HeapTrace& t, const std::function<std::string(u64)>& site, const std::function<bool(u64)>& skip);

}  // namespace blit

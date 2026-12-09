// ESP-IDF's heap tracing (heaptrace.hpp): a standalone dump as ESP-IDF 5
// prints it (and 4's, without capabilities), read, its records put
// together by call site past the heap's own functions.
#include <cstdio>
#include <string>

#include "heaptrace.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static const char* kDump =
    "I (300) main: starting\r\n"
    "====== Heap Trace: 2 records (2 capacity) ======\r\n"
    "    old dump\r\n"
    "====== Heap Trace Summary ======\r\n"
    "================================\r\n"
    "I (900) main: again\r\n"
    "====== Heap Trace: 4 records (100 capacity) ======\r\n"
    "    6 bytes (@ 0x3ffaf214, Internal) allocated CPU 0 ccount 0x2e9b7384 caller 0x400d0100:0x400d276d:0x400d27c1\r\n"
    "0x400d276d: make_buffer at /p/main/main.c:74\r\n"
    "    9 bytes (@ 0x3ffaf224, Internal) allocated CPU 0 ccount 0x2e9b79c0 caller 0x400d0100:0x400d276d:0x400d27c1\r\n"
    "    32 bytes (@ 0x3ffb0000, PSRAM) allocated CPU 1 ccount 0x2e9c0000 caller 0x400d0100:0x400d3000:0x400d27c1\r\n"
    "    freed by 0x400d0200:0x400d3010\r\n"
    "    4 bytes (@ 0x3ffaf300, Internal) allocated CPU 0 ccount 0x2e9c1000 caller 0x400d5000:0x400d27c1\r\n"
    "====== Heap Trace Summary ======\r\n"
    "Mode: Heap Trace All\r\n"
    "19 bytes 'leaked' in trace (3 allocations)\r\n"
    "records: 4 (100 capacity, 4 high water mark)\r\n"
    "total allocations: 4\r\n"
    "total frees: 1\r\n"
    "================================\r\n";

int main() {
    const HeapTrace t = heap_trace_read(kDump);
    check("the last dump", std::string(t.found ? "found " : "") + std::to_string(t.records) + " of " + std::to_string(t.capacity) + ", " + std::to_string(t.list.size()) + " read", "found 4 of 100, 4 read");
    const HeapRecord& r = t.list[0];
    check("a record", std::to_string(r.bytes) + " " + std::to_string(r.addr) + " " + r.caps + " cpu " + std::to_string(r.cpu) + " " + std::to_string(r.callers.size()) + " callers",
          "6 1073410580 Internal cpu 0 3 callers");
    check("freed", std::string(t.list[2].freed ? "freed" : "not") + " by " + std::to_string(t.list[2].freed_by.size()), "freed by 2");
    check("the summary", t.mode + " | " + std::to_string(t.leaked_bytes) + " in " + std::to_string(t.leaked_allocs) + " | " + std::to_string(t.total_allocs) + "/" + std::to_string(t.total_frees) +
                             " | hw " + std::to_string(t.high_water) + (t.overflowed ? " overflowed" : ""),
          "Heap Trace All | 19 in 3 | 4/1 | hw 4");
    // 0x400d0100 is malloc (the heap's own), 0x400d5000 too: the sites are their callers.
    auto own = [](u64 a) { return a == 0x400d0100 || a == 0x400d5000; };
    auto where = [](u64 a) { return a == 0x400d276d ? std::string("make_buffer at /p/main/main.c:74") : std::string(); };
    const std::vector<HeapSite> s = heap_sites(t, where, own);
    std::string got;
    for (const HeapSite& x : s) {
        char b[160];
        std::snprintf(b, sizeof b, "%s0x%llx %s %llu/%llu live %llu/%llu", got.empty() ? "" : " | ", static_cast<unsigned long long>(x.addr), x.where.c_str(), (unsigned long long)x.allocs,
                      (unsigned long long)x.bytes, (unsigned long long)x.live, (unsigned long long)x.live_bytes);
        got += b;
    }
    check("by call site, what is still allocated first", got,
          "0x400d276d make_buffer at /p/main/main.c:74 2/15 live 2/15 | 0x400d27c1  1/4 live 1/4 | 0x400d3000  1/32 live 0/0");
    check("old ESP-IDF 4", std::to_string(heap_trace_read("====== Heap Trace: 1 records (10 capacity) ======\n    8 bytes (@ 0x3ffb1000) allocated CPU 0 ccount 0x1 caller 0x400d1111:0x400d2222\n").list[0].callers[1]),
          std::to_string(0x400d2222));
    check("full: overflowed", heap_trace_read("====== Heap Trace: 2 records (2 capacity) ======\n").overflowed ? "yes" : "no", "yes");
    check("none", heap_trace_read("I (1) boot: hello\n").found ? "found" : "none", "none");
    if (!failed) std::printf("heaptrace: all passed\n");
    return failed ? 1 : 0;
}

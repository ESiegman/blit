// The live heap map (heapmap.hpp and beside it): a heap arranged, its holes
// and how broken up they leave it, whose share grows; the file blit's
// allocator writes, read as it is being written; the heaps of the
// allocators boards have, each laid out here in a target's memory as its
// source does and walked back (each walk was checked against the real ones
// too: FreeRTOS's heap_1 to heap_5, newlib's two, picolibc's, Zephyr's and
// ESP-IDF's, under QEMU); and the map laid out, drawn and pointed at.
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "amount.hpp"
#include "heapdraw.hpp"
#include "heapfile.hpp"
#include "heapmap.hpp"
#include "heaptarget.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string hex(u64 x) {
    char b[24];
    std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(x));
    return b;
}

// An arena's share of a view, then its blocks: "NAME lo-hi: at+size, ...".
static std::string told(const HeapView& v) {
    std::string out;
    for (const HeapArena& a : v.arenas) {
        out += (out.empty() ? "" : " | ") + a.name + " " + hex(a.lo) + "-" + hex(a.hi) + ":";
        for (size_t i = a.first; i < a.first + a.count; ++i) out += " " + hex(v.blocks[i].at) + "+" + std::to_string(v.blocks[i].size);
        out += "; free " + std::to_string(a.free) + " in " + std::to_string(a.holes) + ", most " + std::to_string(a.largest);
    }
    return out;
}

static HeapGroup group(const std::string& key) {
    HeapGroup g;
    g.key = g.place.name = key;
    return g;
}

// ---------------------------------------------------------------- the model

static void arranged() {
    HeapView v;
    v.arenas.push_back({.name = "A", .lo = 0x1000, .hi = 0x2000, .gap = 16});
    v.groups = {group("a"), group("b")};
    // (Out of order; one freed, its place given to a younger one in part; one in no arena.)
    v.blocks = {{.at = 0x1200, .size = 0x100, .group = 1, .born = 5}, {.at = 0x1000, .size = 0x100, .born = 1}, {.at = 0x1110, .size = 0x10, .born = 2}, {.at = 0x1280, .size = 0x20, .born = 1},
                {.at = 0x9000, .size = 0x40, .asked = 0x30, .group = 1, .born = 3}};
    heap_arrange(&v);
    check("holes, the allocator's own words between blocks no hole", told(v), "A 1000-2000: 1000+256 1110+16 1200+256; free 3552 in 2, most 3328 | Blocks with memory of their own 9000-9040: 9000+64; free 0 in 0, most 0");
    check("each holder's sum, of what was asked for", std::to_string(v.groups[0].bytes) + ", " + std::to_string(v.groups[1].bytes) + ", " + std::to_string(v.bytes), "272, 304, 576");
    const auto at = [&](u64 a) {
        const HeapSpot s = heap_at(v, v.arenas[0], a);
        return std::string(s.block ? "block " : "hole ") + hex(s.lo) + "-" + hex(s.hi);
    };
    check("what is at an address", at(0x10ff) + ", " + at(0x1150) + ", " + at(0x1200) + ", " + at(0x1fff), "block 1000-1100, hole 1120-1200, block 1200-1300, hole 1300-2000");
}

static void broken_up() {
    const auto heap = [](int holes, u64 rest) {
        HeapView v;
        v.title = "t", v.allocator = "x";
        v.arenas.push_back({.name = "A", .lo = 0, .hi = static_cast<u64>(holes) * 2048 + rest});
        for (int i = 0; i < holes; ++i) v.blocks.push_back({.at = static_cast<u64>(i) * 2048 + 1024, .size = 1024});
        heap_arrange(&v);
        return heap_lines(v)[2];
    };
    check("every other block free", heap(20, 0), "Fragmented: 20 KB free is in 20 holes, the largest 1 KB (95% of it elsewhere)");
    check("a few holes, and all the rest", heap(4, 65536), "Free room: 68 KB free is in 5 holes, the largest 64 KB (6% of it elsewhere)");
    HeapView full;
    full.arenas.push_back({.name = "A", .lo = 0, .hi = 1024});
    full.blocks.push_back({.at = 0, .size = 1024});
    heap_arrange(&full);
    check("none free", heap_lines(full)[2], "No free room between the blocks");
}

// A holder's blocks at each read, and whether it is said to grow after the last.
static std::string grows(const std::vector<int>& counts) {
    HeapTrend t;
    std::string said;
    u64 now = 0;
    for (const int n : counts) {
        HeapView v;
        v.now = now += 1000;
        v.arenas.push_back({.name = "A", .lo = 0, .hi = 1 << 20});
        v.groups = {group("steady"), group("other")};
        for (int i = 0; i < 5; ++i) v.blocks.push_back({.at = static_cast<u64>(i) * 64, .size = 64});
        for (int i = 0; i < n; ++i) v.blocks.push_back({.at = 4096 + static_cast<u64>(i) * 64, .size = 64, .group = 1});
        heap_arrange(&v);
        t.take(&v, false);
        said = heap_growth_words(v);
        if (v.groups[0].growth.grows) return "the steady one grows";
    }
    return said.empty() ? "no" : said;
}

static void growth() {
    check("a leak", grows({1, 3, 5, 7, 9, 11}), "Keeps growing: other, +640 B in 10 blocks over 5 s");
    check("a leak that is swept now and then, but never clean", grows({10, 20, 30, 28, 40, 50, 48, 60}), "Keeps growing: other, +3.1 KB in 50 blocks over 7 s");
    check("a cache that filled", grows({10, 60, 90, 100, 100, 100, 100, 100, 100, 100, 100}), "no");
    check("as much freed as made", grows({10, 40, 5, 42, 8, 45, 6, 41}), "no");
    check("one more of a great many", grows({1000, 1001, 1002, 1003, 1004}), "no");
    std::vector<int> many;
    for (int i = 0; i < 500; ++i) many.push_back(i);
    check("hundreds of reads, thinned out", grows(many), "Keeps growing: other, +31.2 KB in 499 blocks over 8 min 19 s");

    // Named otherwise from one read on (its lines found): what it held before goes on.
    HeapTrend t;
    HeapView v, w;
    for (int turn = 1; turn <= 6; ++turn) {
        const auto made = [&](const char* name) {
            HeapView x;
            x.now = static_cast<u64>(turn) * 1000;
            x.groups = {group(name)};
            for (int i = 0; i < turn; ++i) x.blocks.push_back({.at = 4096 + static_cast<u64>(i) * 64, .size = 64});
            heap_arrange(&x);
            return x;
        };
        v = made(turn < 4 ? "0x4711" : "leak");
        if (turn == 4) w = made("0x4711"), t.renamed(w, v);
        t.take(&v, true);
    }
    check("under another name, on from what it was", heap_growth_words(v), "Keeps growing: leak, +320 B in 5 blocks over 5 s");
    check("a board's blocks, from when each was first seen", std::to_string(v.blocks[0].born) + ", " + std::to_string(v.blocks[5].born), "1000, 6000");
}

// ---------------------------------------------------------------- the file

struct Written {
    std::string path = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/heapmap_test.heap";
    HeapShareHead h{};
    FILE* f = std::fopen(path.c_str(), "w+b");
    ~Written() { std::fclose(f), (void)::unlink(path.c_str()); }
    template <class T>
    void put(u64 table, u64 i, const T& x) {
        (void)std::fseek(f, static_cast<long>(table + i * sizeof(T)), SEEK_SET);
        (void)std::fwrite(&x, sizeof x, 1, f);
    }
    void block(u64 addr, u32 size, u32 spare, u32 site, u32 born, bool whole = true) {
        HeapShareBlock b{};
        b.addr = addr, b.size = size, b.spare = spare, b.site = site, b.born = born;
        b.check = heapshare_check(b.addr, b.size, b.spare, b.site, b.born) + (whole ? 0 : 1);
        put(HEAPSHARE_AT_BLOCKS, h.blocks++, b);
    }
    void site(std::vector<u32> frames, u64 made, u64 freed) {
        HeapShareSite s{};
        s.made = made, s.freed = freed, s.depth = static_cast<u32>(frames.size());
        std::ranges::copy(frames, s.frame);
        put(HEAPSHARE_AT_SITES, h.sites++, s);
    }
    void frame(u64 addr, u32 image, const char* name) {
        HeapShareFrame x{};
        x.addr = addr, x.image = image;
        std::snprintf(x.name, sizeof x.name, "%s", name);
        put(HEAPSHARE_AT_FRAMES, h.frames++, x);
    }
    void image(u64 base, const char* path_) {
        HeapShareImage x{};
        x.base = base;
        std::snprintf(x.path, sizeof x.path, "%s", path_);
        put(HEAPSHARE_AT_IMAGES, h.images++, x);
    }
    void region(u64 lo, u64 hi, const char* name) {
        HeapShareRegion x{};
        x.lo = lo, x.hi = hi;
        std::snprintf(x.name, sizeof x.name, "%s", name);
        put(HEAPSHARE_AT_REGIONS, h.regions++, x);
    }
    void done() { put(0, 0, h), (void)std::fflush(f); }
};

static void a_file() {
    Written w;
    HeapRaw raw;
    std::string why;
    bool ok = heap_file_read(w.path, &raw, &why);
    check("a file not begun", std::to_string(ok) + ": " + why, "0: it is not a heap map's file, or has not begun");
    ok = heap_file_read(w.path + ".none", &raw, &why);
    check("no file", std::to_string(ok) + ": " + why, "0: there is no such file");
    w.h.magic = HEAPSHARE_MAGIC, w.h.pid = 4321, w.h.now = 9000, w.h.made = 12, w.h.freed = 6, w.h.most = 5000;
    std::snprintf(w.h.allocator, sizeof w.h.allocator, "glibc malloc");
    std::snprintf(w.h.program, sizeof w.h.program, "/w/leaky");
    w.image(0x400000, "/w/leaky"), w.image(0x7f0000000000, "/usr/lib/libstdc++.so.6");
    w.frame(0x7f0000001000, 1, "_Znwm"), w.frame(0x401000, 0, ""), w.frame(0x402000, 0, "main");
    w.site({}, 0, 0), w.site({}, 1, 0);           // past the most kept, and before it began
    w.site({0, 1, 2}, 8, 5), w.site({1, 2}, 3, 1);  // through operator new, and straight from malloc
    w.region(0x500000, 0x521000, "[heap]");
    w.region(0x7f1000000000, 0x7f1000021000, "");
    w.region(0x7f2000000000, 0x7f2000050000, "");
    w.block(0x5002a0, 72704, 8, HEAPSHARE_EARLY, 0);
    w.block(0x513000, 100, 4, 2, 1000), w.block(0x513070, 100, 4, 2, 2000), w.block(0x514000, 100, 4, 2, 2500, false);
    w.block(0x7f1000000b70, 40, 0, 3, 3000);        // a thread's arena
    w.block(0x7f2000000010, 200000, 80, 3, 4000);   // a large block's own mapping
    w.done();
    ok = heap_file_read(w.path, &raw, &why);
    check("read", std::to_string(ok) + " with " + std::to_string(raw.blocks.size()) + " blocks, the one half written left out", "1 with 5 blocks, the one half written left out");
    HeapShareHead head;
    const bool begun = heap_file_head(w.path, &head, &why);
    check("its first part alone", std::to_string(begun) + " " + std::to_string(head.pid), "1 4321");
    HeapView v = heap_file_view(raw, {});
    check("the arenas", told(v),
          "Main heap 500000-521000: 5002a0+72712 513000+104 513070+104; free 61568 in 2, most 57128 | Thread arena 1 7f1000000000-7f1000021000: 7f1000000b70+40; free 132200 in 1, most 132200 | "
          "Blocks with memory of their own 7f2000000010-7f2000030da0: 7f2000000010+200080; free 0 in 0, most 0");
    const auto held = [&] {
        std::string s;
        for (const u32 i : heap_order(v)) s += (s.empty() ? "" : " | ") + v.groups[i].place.name + ":" + std::to_string(v.groups[i].place.line) + " " + std::to_string(v.groups[i].count) + " of " + std::to_string(v.groups[i].made);
        return s;
    };
    HeapRaw grown = raw;  // the main heap grew after it was last looked at: up to its last block, and not into what follows
    grown.blocks.push_back(raw.blocks.back());
    grown.blocks.back().addr = 0x700000, grown.blocks.back().size = 1000, grown.blocks.back().spare = 8;
    check("a heap that grew since", told(heap_file_view(grown, {})).substr(0, 24), "Main heap 500000-701000:");
    check("before its frames are named", held(), "leaky+0x1000:0 4 of 11 | allocated before the program began (the loader, the libraries):0 1 of 1");
    // A Mac's: a zone's regions side by side, of which little is in use: what is far from any block is no arena's.
    HeapRaw mac = raw;
    mac.regions.clear(), mac.blocks.clear();
    const auto zone = [&](u64 lo, u64 hi, const char* called) {
        HeapShareRegion x{.lo = lo, .hi = hi, .name = {}};
        std::snprintf(x.name, sizeof x.name, "%s", called);
        mac.regions.push_back(x);
    };
    zone(0x1000000, 0x1800000, "MALLOC_SMALL"), zone(0x2000000, 0x2100000, "MALLOC_TINY"), zone(0x3000000, 0x23000000, "MALLOC_NANO"), zone(0x40000000, 0x40100000, "MALLOC_LARGE");
    for (const auto& [addr, size] : {std::pair<u64, u64>{0x1004000, 1024}, {0x1005000, 1024}, {0x1500000, 16384}, {0x1508000, 1024}, {0x2000400, 96}, {0x3000000, 48}, {0x3009000, 48}, {0x40000000, 65536}}) {
        HeapShareBlock b{};
        b.addr = addr, b.size = size, b.site = 2;
        mac.blocks.push_back(b);
    }
    check("a Mac's zones", told(heap_file_view(mac, {})),
          "Small zone 1004000-1008000: 1004000+1024 1005000+1024; free 14336 in 2, most 11264 | Small zone 1500000-150c000: 1500000+16384 1508000+1024; free 31744 in 2, most 16384 | "
          "Tiny zone 2000000-2004000: 2000400+96; free 16288 in 2, most 15264 | Nano zone 3000000-3004000: 3000000+48; free 16336 in 1, most 16336 | Nano zone 3008000-300c000: 3009000+48; free 16336 in 2, most 12240 | "
          "Blocks with memory of their own 40000000-40010000: 40000000+65536; free 0 in 0, most 0");
    HeapNames names;
    const auto name = [](const char* n, const char* file, u32 line) {
        AllocName a;
        a.name = n, a.file = file, a.line = line;
        return a;
    };
    names[0x401000] = {name("std::vector<int>::push_back(int const&)", "/usr/include/c++/16/bits/stl_vector.h", 1200), name("leak(int)", "/w/leaky.cpp", 12)};
    names[0x402000] = {name("main", "/w/leaky.cpp", 40)};
    v = heap_file_view(raw, names);
    check("named: the program's own line, not the library's inlined in it", held(), "leak(int):12 4 of 11 | allocated before the program began (the loader, the libraries):0 1 of 1");
    const HeapGroup& g = v.groups[heap_order(v)[0]];
    std::string stack;
    for (const HeapPlace& p : g.stack) stack += p.name + " ";
    check("its stack, from the program's own on", stack, "std::vector<int>::push_back(int const&) leak(int) main ");
    check("what a block says", heap_spot_words(v, heap_at(v, v.arenas[0], 0x513010)), "0x513000 \xC2\xB7 100 B (takes 104 B) \xC2\xB7 held for 8 s \xC2\xB7 leak(int) (leaky.cpp:12)");
    check("what is asked of what names lines", heap_frames_text(raw, 2).substr(0, 2) == heap_frames_text(raw, 0).substr(0, 2) && heap_frames_text(raw, 3).empty() ? "the new ones" : heap_frames_text(raw, 2), "the new ones");
}

// ---------------------------------------------------------------- boards

struct Target {
    std::map<u64, u8> b;
    int ptr = 4;
    void w(u64 a, u64 x, int n = 0) {
        for (int i = 0; i < (n ? n : ptr); ++i) b[a + static_cast<u64>(i)] = static_cast<u8>(x >> (8 * i));
    }
    void room(u64 lo, u64 hi) {
        for (u64 a = lo; a < hi; ++a) b.try_emplace(a, static_cast<u8>(0));
    }
    std::string read(u64 a, u64 n) const {
        std::string out;
        for (u64 i = 0; i < n; ++i) {
            const auto it = b.find(a + i);
            if (it == b.end()) break;
            out += static_cast<char>(it->second);
        }
        return out;
    }
};

// The walk run until it wants nothing more, as the feature runs it.
static HeapView walk(const Target& t, const std::string& layout, int* rounds = nullptr) {
    RtosLayout l;
    (void)l.read(layout + "P " + std::to_string(t.ptr) + "\n");
    RtosMemory m;
    HeapView v;
    if (!heap_known(l)) return v.note = "not known", v;
    int n = 0;
    while (!heap_target_walk(l, m, &v) && ++n < 200) {
        const auto want = m.wanted();
        m.clear_wanted();
        for (const auto& [a, len] : want) m.take(a, t.read(a, len), len);
    }
    if (rounds) *rounds = n;
    return v;
}

static std::string sym(const char* name, u64 at, u64 size) { return "S " + std::string(name) + " " + std::to_string(at) + " " + std::to_string(size) + "\n"; }

struct Piece {
    u64 size;
    bool held;
};
const std::vector<Piece> kPieces = {{64, true}, {128, false}, {48, true}, {48, true}, {256, false}, {1024, true}, {4096, false}};

// FreeRTOS's blocks from `at` on, each {next free, size}, the free ones linked from xStart to pxEnd.
static u64 freertos(Target& t, u64 at, u64 start, bool bit, u64 canary = 0, u64 last = 0) {
    const u64 p = static_cast<u64>(t.ptr);
    u64 prev = start;
    t.room(0x20000000, 0x20000100), t.room(at - 64, at);
    for (const Piece& x : kPieces) {
        t.room(at, at + x.size);
        t.w(at + p, x.size | (bit && x.held ? 1ull << (8 * p - 1) : 0));
        if (!x.held) t.w(prev, at ^ canary), prev = at;
        at += x.size;
    }
    t.room(at, at + 64);
    t.w(prev, (last ? last : at) ^ canary), t.w(at, 0), t.w(at + p, 0);
    return at;
}

static void freertos_heaps() {
    const std::string block = "Z block 8\nT block pxNextFreeBlock 0 4\nT block xBlockSize 4 4\n";
    const std::string want = ": 20001008+64 200010c8+48 200010f8+48 20001228+1024; free 4480 in 3, most 4096";
    {
        Target t;
        const u64 end = freertos(t, 0x20001008, 0x20000000, true);
        t.w(0x20000010, end), t.w(0x20000014, 4000), t.w(0x20000018, 9), t.w(0x2000001c, 5), t.w(0x20000004, 0), t.w(0x20001000, 0, 8);
        const std::string l = block + sym("xStart", 0x20000000, 8) + sym("pxEnd", 0x20000010, 4) + sym("ucHeap", 0x20001004, 5676) + sym("xMinimumEverFreeBytesRemaining", 0x20000014, 4) + sym("xNumberOfSuccessfulAllocations", 0x20000018, 4) + sym("xNumberOfSuccessfulFrees", 0x2000001c, 4);
        int rounds = 0;
        HeapView v = walk(t, l, &rounds);
        check("heap_4", told(v), "FreeRTOS heap_4 20001008-20002628" + want);
        check("heap_4: its counts", heap_lines(v)[1], "1.2 KB held in 4 blocks \xC2\xB7 1.2 KB at most \xC2\xB7 9 allocations, 5 frees \xC2\xB7 least ever free 3.9 KB");
        check("heap_4: a few reads, each more than it was asked", rounds <= 9 ? "yes" : std::to_string(rounds), "yes");
        check("heap_4: by size, where the kernel does not say what they are", v.groups[1].place.name + ", " + std::to_string(v.groups[1].count), "blocks of 48 B, 2");
        // A block written past its end: the next one's header is no size.
        t.w(0x200010cc, 0x41414141);
        v = walk(t, l);
        check("heap_4, written over", std::to_string(v.broken) + ": " + v.note, "1: FreeRTOS heap_4: the header at 0x200010c8 is no block's: written over, by the block before it as a rule");
        check("heap_4, written over: what comes before it", told(v), "FreeRTOS heap_4 20001008-200010c8: 20001008+64; free 128 in 1, most 128");
        t.w(0x20000010, 0);
        check("heap_4, before the first allocation", told(walk(t, l)), "FreeRTOS heap_4 20001008-20002630:; free 5672 in 1, most 5672");
    }
    {
        Target t;
        const u64 end = freertos(t, 0x20001020, 0x20000000, true, 0x5a3c1230);
        t.w(0x20000010, end), t.w(0x20000014, 0x5a3c1230), t.w(0x20000004, 0), t.room(0x20001000, 0x20001020);
        check("heap_4: a port aligned to 32, its pointers under a canary", told(walk(t, block + sym("xStart", 0x20000000, 8) + sym("pxEnd", 0x20000010, 4) + sym("xHeapCanary", 0x20000014, 4) + sym("ucHeap", 0x20001004, 5700))).substr(0, 43),
              "FreeRTOS heap_4 20001020-20002640: 20001020");
    }
    for (const bool bit : {true, false}) {
        Target t;
        (void)freertos(t, 0x20001008, 0x20000000, bit, 0, 0x20000020);
        t.w(0x20000004, 0), t.w(0x20000020, 0, 8), t.w(0x20001000, 0, 8);
        check(bit ? "heap_2" : "heap_2 before FreeRTOS 10.6, which marks no block", told(walk(t, block + sym("xStart", 0x20000000, 8) + sym("xEnd", 0x20000020, 8) + sym("ucHeap", 0x20001004, 5672))), "FreeRTOS heap_2 20001008-20002628" + want);
    }
    {
        Target t;
        t.room(0x20000000, 0x20000100);
        t.w(0x20000000, 300), t.room(0x20001000, 0x20001400);
        const HeapView v = walk(t, sym("xNextFreeByte", 0x20000000, 4) + sym("ucHeap", 0x20001000, 1024));
        check("heap_1", told(v), "FreeRTOS heap_1 20001000-20001400: 20001000+300; free 724 in 1, most 724");
    }
    // heap_5: two regions, the first one's end linked to the second's first free block.
    Target t;
    const std::string l = block + "Z hregion 8\nT hregion pucStartAddress 0 4\nT hregion xSizeInBytes 4 4\n" + sym("xStart", 0x20000000, 8) + sym("pxEnd", 0x20000010, 4);
    const u64 end = freertos(t, 0x20001000, 0x20000000, true);
    t.room(0x30000000, 0x30000200);
    t.w(0x30000004, 0x80000100), t.w(end, 0x30000100), t.w(0x30000104, 0xf0), t.w(0x30000100, 0x300001f0), t.w(0x300001f0, 0), t.w(0x300001f4, 0), t.w(0x20000010, 0x300001f0), t.w(0x20000004, 0);
    t.w(0x20000040, 0x20001000), t.w(0x20000044, 5672), t.w(0x20000048, 0x30000000), t.w(0x2000004c, 512), t.w(0x20000050, 0, 8);
    check("heap_5, its regions in a variable", told(walk(t, l + "O hregion 536870976 xRegions\n")),
          "FreeRTOS heap_5, region 1 20001000-20002620: 20001000+64 200010c0+48 200010f0+48 20001220+1024; free 4480 in 3, most 4096 | FreeRTOS heap_5, region 2 30000000-300001f0: 30000000+256; free 240 in 1, most 240");
    const HeapView v = walk(t, l);
    check("heap_5, its regions in none", told(v),
          "FreeRTOS heap_5, region 1 20001040-20002620: 200010c0+48 200010f0+48 20001220+1024; free 4480 in 3, most 4096 | FreeRTOS heap_5, region 2 30000100-300001f0:; free 240 in 1, most 240");
    check("heap_5: what that leaves out", v.note, "FreeRTOS heap_5: its regions are in no variable, so what is held before each one's first free block is not shown");
}

static void libc_heaps() {
    for (const int ptr : {4, 8}) {
        const u64 p = static_cast<u64>(ptr), ram = 0x20000000;
        const std::string of = ptr == 4 ? ", 32 bits" : ", 64 bits";
        const std::string blocks = ": 20001000+64 200010c0+48 200010f0+48 20001220+1024; free ";
        // newlib: {the size before it, its size | 1 where the one before is held}, to the top.
        Target t;
        t.ptr = ptr;
        t.room(ram, ram + 0x100), t.room(ram + 0x1000, ram + 0x3000);
        u64 at = ram + 0x1000;
        bool held = true;
        for (const Piece& x : kPieces) t.w(at + p, x.size | (held ? 1 : 0)), held = x.held, at += x.size;
        t.w(at + p, 512 | (held ? 1 : 0));
        t.w(ram + 2 * p, at), t.w(ram + 0x80, ram + 0x1000);
        const std::string newlib = sym("__malloc_av_", ram, 0) + sym("__malloc_sbrk_base", ram + 0x80, 0);
        check("newlib" + of, told(walk(t, newlib)), "newlib malloc 20001000-20002820" + blocks + "4992 in 3, most 4608");
        t.w(ram + 0x80, ~0ull);
        check("newlib, nothing allocated yet" + of, walk(t, newlib).note, "newlib's malloc: nothing allocated yet");

        // newlib-nano: {size, next}, the free ones in a list.
        Target n;
        n.ptr = ptr;
        n.room(ram, ram + 0x100), n.room(ram + 0x1000, ram + 0x3000);
        at = ram + 0x1000;
        u64 prev = ram;
        for (const Piece& x : kPieces) {
            n.w(at, x.size);
            if (!x.held) n.w(prev, at), prev = at + p;
            at += x.size;
        }
        n.w(prev, 0), n.w(ram + 0x10, ram + 0x1000), n.w(ram + 0x20, at);
        const std::string nano = sym("__malloc_free_list", ram, 0) + sym("__malloc_sbrk_start", ram + 0x10, 0);
        check("newlib-nano" + of, told(walk(n, nano + sym("heap_end", ram + 0x20, 0))), "newlib-nano malloc 20001000-20002620" + blocks + "4480 in 3, most 4096");
        const HeapView v = walk(n, nano);
        check("newlib-nano, its end in no variable" + of, told(v) + " (" + v.note + ")", "newlib-nano malloc 20001000-20002620" + blocks + "4480 in 3, most 4096 (newlib-nano's malloc: where it ends is not kept, and is taken to be the first word that is no block's)");

        // picolibc: the size, then the block; free by its lowest bit, or (before 1.8.7) by the list alone.
        for (const bool bit : {true, false}) {
            Target c;
            c.ptr = ptr;
            c.room(ram, ram + 0x100), c.room(ram + 0x1000, ram + 0x3000);
            at = ram + 0x1000, prev = ram;
            for (const Piece& x : kPieces) {
                c.w(at, x.size | (bit && !x.held ? 1 : 0));
                if (!x.held) c.w(prev, at + p), prev = at + p;
                at += x.size;
            }
            c.w(prev, 0), c.w(ram + 0x10, ram + 0x1000), c.w(ram + 0x20, at);
            check(std::string("picolibc") + (bit ? "" : ", an older one") + of, told(walk(c, nano + sym("__malloc_sbrk_top", ram + 0x20, 0))), "picolibc malloc 20001000-20002620" + blocks + "4480 in 3, most 4096");
        }
    }
}

static void zephyr_heaps() {
    // struct z_heap at the memory's start: its own chunk, then the rest in
    // chunks of 8 bytes, {left size, size << 1 | held}, to end_chunk.
    for (const bool wide : {false, true}) {
        Target t;
        t.room(0x20000000, 0x20000100), t.room(0x20001000, 0x20003000);
        const int f = wide ? 4 : 2;
        u64 at = 0x20001000;
        const auto chunk = [&](u64 size, bool held) { t.w(at + static_cast<u64>(f), size / 8 << 1 | (held ? 1 : 0), f), at += size; };
        chunk(64, true);
        for (const Piece& x : kPieces) chunk(x.size, x.held);
        if (wide) t.room(at, at + 16), chunk(0x40000, false);
        t.w(0x20001008, (at - 0x20001000) / 8, 4);
        t.room(at, at + 16), t.w(at + static_cast<u64>(f), 1, f);
        t.w(0x20000010, 0x20001000), t.w(0x20000050, 0);
        const std::string l = "Z zkheap 40\nT zkheap heap 0 12\nT zkheap heap.heap 0 4\nZ zheap 40\nT zheap end_chunk 8 4\nO zkheap 536870928 _system_heap\nO zkheap 536870992 later\n";
        check(wide ? "Zephyr's, of more than 256 KB" : "Zephyr's", told(walk(t, l)),
              std::string("Zephyr _system_heap 20001040-") + (wide ? "20042660" : "20002660") + ": 20001040+64 20001100+48 20001130+48 20001260+1024; free " + (wide ? "266624 in 3, most 266240" : "4480 in 3, most 4096"));
    }
}

static void esp_idf_heaps() {
    // A list of regions, one not in use yet; in each its structure, TLSF's
    // own (0x40 bytes: by its `size`, or as long as its type before ESP-IDF 5),
    // and the blocks: {size without this word | 1 free | 2 the one before is}.
    for (const bool says : {true, false}) {
        Target t;
        t.room(0x20000000, 0x20000100), t.room(0x20001000, 0x20003000);
        u64 at = 0x20001060;
        bool held = true;
        for (const Piece& x : kPieces) t.w(at, (x.size - 4) | (x.held ? 0 : 1) | (held ? 0 : 2)), held = x.held, at += x.size;
        t.w(at, 2);
        t.w(0x20000000, 0x20000040);                                                                  // registered_heaps
        t.w(0x20000050, 0), t.w(0x20000054, 0x20000060);                                              // {start, end, .., heap 16, next 20}
        t.w(0x20000060, 0x20001000), t.w(0x20000064, at + 16), t.w(0x20000070, 0x20001000), t.w(0x20000074, 0);
        t.w(0x20001008, 900), t.w(0x20001010, 0x20001020), t.w(0x20001034, says ? 0x40 : 0xdead);
        const std::string l = "Z idfheap 24\nT idfheap start 0 4\nT idfheap end 4 4\nT idfheap heap 16 4\nT idfheap next 20 4\nT idfheap next.sle_next 20 4\n"
                              "Z multiheap 20\nT multiheap minimum_free_bytes 8 4\nT multiheap heap_data 16 4\nZ tlsf 64\n" + std::string(says ? "T tlsf size 20 4\n" : "") + sym("registered_heaps", 0x20000000, 4);
        const HeapView v = walk(t, l);
        check(says ? "ESP-IDF's" : "ESP-IDF's before 5.0", told(v) + ", least " + std::to_string(v.least_free), "ESP-IDF heap 1 20001060-20002680: 20001060+64 20001120+48 20001150+48 20001280+1024; free 4480 in 3, most 4096, least 900");
    }
}

static void by_its_symbols() {
    std::string got;
    for (const char* name : {"main", "xStart", "xNextFreeByte", "__malloc_av_", "__malloc_free_list", "_kernel", "registered_heaps", "", "xStar"}) got += heap_in([&](std::string_view x) { return x == name; }) ? '1' : '0';
    check("which firmware may have one", got, "011111100");
}

static void who_holds() {
    // A task whose stack and control block are blocks of the heap: named by the kernel's lists.
    Target t;
    const u64 end = freertos(t, 0x20001000, 0x20000000, true);
    t.w(0x20000010, end), t.w(0x20000004, 0), t.room(0x20000000, 0x20000400);
    const u64 tcb = 0x20001008, stack = 0x20001228;
    const std::string l = "Z block 8\nT block pxNextFreeBlock 0 4\nT block xBlockSize 4 4\n" + sym("xStart", 0x20000000, 8) + sym("pxEnd", 0x20000010, 4) + sym("ucHeap", 0x20001000, 5672) +
                          "Z tcb 56\nT tcb pxTopOfStack 0 4\nT tcb xStateListItem 4 20\nT tcb xStateListItem.xItemValue 4 4\nT tcb xStateListItem.pxNext 8 4\nT tcb xStateListItem.pvOwner 16 4\n"
                          "T tcb xEventListItem 4 20\nT tcb xEventListItem.xItemValue 4 4\nT tcb xEventListItem.pxNext 8 4\nT tcb xEventListItem.pvOwner 16 4\nT tcb xEventListItem.pxContainer 20 4\nT tcb uxPriority 24 4\nT tcb pxStack 28 4\nT tcb pcTaskName 32 16\n"
                          "Z list 20\nT list uxNumberOfItems 0 4\nT list pxIndex 4 4\nT list xListEnd 8 12\nT list xListEnd.xItemValue 8 4\nT list xListEnd.pxNext 12 4\n" +
                          sym("pxCurrentTCB", 0x20000100, 4) + sym("pxReadyTasksLists", 0x20000200, 20);
    t.w(0x20000100, tcb), t.w(0x20000200, 1), t.w(0x20000204, 0x20000208), t.w(0x20000208, 0xffffffff), t.w(0x2000020c, tcb + 4);
    t.w(tcb, stack + 900), t.w(tcb + 4, 0), t.w(tcb + 8, 0x20000208), t.w(tcb + 16, tcb), t.w(tcb + 20, 0x20000200), t.w(tcb + 24, 1), t.w(tcb + 28, stack);
    const char name[16] = "blink";
    for (u64 i = 0; i < 16; ++i) t.w(tcb + 32 + i, static_cast<u8>(name[i]), 1);
    const HeapView v = walk(t, l);
    std::string s;
    for (const u32 i : heap_order(v)) s += (s.empty() ? "" : ", ") + v.groups[i].place.name;
    check("a task's stack and control block", s, "blink's stack, blocks of 48 B, blink's control block");
    check("a firmware with none of them", walk(t, "").note, "not known");
}

static void while_it_runs() {
    // A chain changed as it is read: tried again until it holds still.
    Target t;
    const u64 end = freertos(t, 0x20001000, 0x20000000, true);
    t.w(0x20000010, end), t.w(0x20000004, 0);
    RtosLayout l;
    (void)l.read("Z block 8\nT block pxNextFreeBlock 0 4\nT block xBlockSize 4 4\n" + sym("xStart", 0x20000000, 8) + sym("pxEnd", 0x20000010, 4) + sym("ucHeap", 0x20001000, 5672) + "P 4\n");
    HeapLive live(l);
    HeapView v;
    std::string why;
    int reads = 0;
    const auto read = [&](u64 a, u32 n, std::string* bytes, std::string*) {
        *bytes = t.read(a, n);
        if (++reads == 2) t.w(0x20001044, 7);  // (torn: a size of no block)
        if (reads == 4) t.w(0x20001044, 128);
        return !bytes->empty();
    };
    bool whole = live.pass(read, &v, &why);
    check("live", std::to_string(whole) + std::to_string(v.broken) + " " + std::to_string(v.blocks.size()), "10 4");
    t.w(0x20001044, 7), reads = 100;
    whole = live.pass(read, &v, &why);
    check("live, and never whole", std::to_string(whole) + std::to_string(v.broken), "11");
    whole = live.pass([](u64, u32, std::string*, std::string* w) { return *w = "the server went away", false; }, &v, &why);
    check("live, its link gone", std::to_string(whole) + " " + why, "0 the server went away");
}

// ---------------------------------------------------------------- drawn

static void drawn() {
    HeapView v;
    v.now = 10'000;
    v.arenas.push_back({.name = "A", .lo = 0x10000, .hi = 0x20000});
    v.arenas.push_back({.name = "B", .lo = 0x40000, .hi = 0x41000});
    v.groups = {group("a"), group("b")};
    v.groups[1].growth.grows = true;
    for (u64 i = 0; i < 32; ++i) v.blocks.push_back({.at = 0x10000 + i * 2048, .size = 1024, .group = i % 2 ? 1u : 0u, .born = i * 300});
    v.blocks.push_back({.at = 0x90000, .size = 3000}), v.blocks.push_back({.at = 0xa0000, .size = 1000, .group = 1});
    heap_arrange(&v);
    HeapInks inks;
    inks.take(v);
    HeapAsk a{.w = 512, .h = 400, .label = 16, .hole = {0.1f, 0.1f, 0.1f}};
    const HeapLayout l = heap_layout(v, a);
    std::string s;
    for (const HeapStrip& x : l.strips) s += v.arenas[x.arena].name.substr(0, 6) + " " + std::to_string(x.rows) + ", ";
    check("all of it in the room, rows of one size", s + std::to_string(l.row_bytes) + " a row, " + (l.height <= a.h ? "fits" : "does not"), "A 32, B 2, Blocks 1, 2048 a row, fits");
    const std::vector<u8> px = heap_draw(v, l, a, inks, 0);
    const auto at = [&](int x, int y) {
        const u8* p = px.data() + (static_cast<size_t>(y) * 512 + static_cast<size_t>(x)) * 4;
        return p[3] ? hex(static_cast<u64>(p[0]) << 16 | static_cast<u64>(p[1]) << 8 | p[2]) : std::string("none");
    };
    const auto ink = [&](u32 g) {
        const HeapInks::Rgb c = inks.of(v, g, true);
        return hex(static_cast<u64>(std::lround(c[0] * 255)) << 16 | static_cast<u64>(std::lround(c[1] * 255)) << 8 | static_cast<u64>(std::lround(c[2] * 255)));
    };
    const int y0 = l.strips[0].y, y1 = y0 + l.row, yb = l.strips[1].y + l.row, yo = l.strips[2].y;
    check("a block, its hole, the next holder's", at(10, y0) + " " + at(300, y0) + " " + at(10, y1), ink(0) + " 1a1a1a " + ink(1));
    check("what grows is red, no other is", std::string(inks.of(v, 1, true)[0] > 0.9f && inks.of(v, 0, true)[0] < 0.6f ? "yes" : "no"), "yes");
    check("no memory between arenas", at(10, l.strips[1].y - 3), "none");
    check("an arena with nothing held", at(10, yb), "1a1a1a");
    check("blocks apart, end to end", at(380, yo) + " " + at(390, yo), ink(0) + " " + ink(1));
    const auto hit = [&](int x, int y) {
        HeapSpot spot;
        return heap_hit(v, l, a.w, x, y, &spot) ? std::string(spot.block ? "block " : "hole ") + hex(spot.lo) + "-" + hex(spot.hi) : std::string("nothing");
    };
    check("pointed at", hit(10, y1) + ", " + hit(300, y0) + ", " + hit(390, yo) + ", " + hit(10, y0 - 5), "block 10800-10c00, hole 10400-10800, block a0000-a03e8, nothing");
    std::string where;
    for (const HeapRect& r : heap_rects(v, l, a.w, 0x10400, 0x10c00)) where += std::to_string(r.x) + "+" + std::to_string(r.w) + " in row " + std::to_string((r.y - y0) / l.row) + ", ";
    check("a stretch over two rows", where, "256+256 in row 0, 0+256 in row 1, ");
    // Small blocks, more than one to a pixel: the one it shows the most of.
    HeapView small;
    small.arenas.push_back({.name = "A", .lo = 0, .hi = 0x10000});
    small.groups = {group("a"), group("b")};
    small.blocks = {{.at = 0, .size = 40}, {.at = 40, .size = 24, .group = 1}, {.at = 64, .size = 80, .group = 1}, {.at = 144, .size = 48}};
    heap_arrange(&small);
    HeapLayout one;
    one.row = 10;
    one.strips.push_back({.y = 0, .rows = 1, .bytes = 0x10000, .row_bytes = 65536, .ends = {}});
    HeapSpot spot;
    std::string shows;
    for (const int x : {0, 1, 2}) shows += heap_hit(small, one, 512, x, 5, &spot) && spot.block ? hex(spot.lo) + " " : "none ";
    check("small blocks: what each pixel shows the most of", shows, "40 90 none ");
    a.zoom = 3;
    const HeapLayout z = heap_layout(v, a);
    check("closer by eight", std::to_string(z.row_bytes) + (z.height > a.h ? ", more than there is room for" : ""), "256, more than there is room for");
    a.picked = 1;
    const std::vector<u8> lit = heap_draw(v, l, a, inks, 0);
    const size_t other = (static_cast<size_t>(y0) * 512 + 10) * 4, mine = (static_cast<size_t>(y1) * 512 + 10) * 4;
    check("one holder lit, the rest dimmed", std::string(lit[mine] == px[mine] && lit[other + 2] < px[other + 2] / 2 ? "yes" : "no"), "yes");
    check("ages: just handed out, the middle, as old as the heap", std::to_string(static_cast<int>(100 * heap_age(v, 10'000))) + " " + time_text(static_cast<double>(heap_age_ms(v, 0.5f)) * 1e6) + " " + std::to_string(static_cast<int>(100 * heap_age(v, 0))), "0 306 ms 100");
    // A colour stays its holder's as others come and go.
    HeapView more = v;
    more.groups.insert(more.groups.begin(), group("new, and larger"));
    for (HeapBlock& b : more.blocks) ++b.group;
    more.blocks.push_back({.at = 0x40000, .size = 4096, .group = 0});
    const HeapInks::Rgb was = inks.of(v, 0, true);
    heap_arrange(&more);
    inks.take(more);
    check("a holder keeps its colour", inks.of(more, 1, true) == was && inks.of(more, 0, true) != was ? "yes" : "no", "yes");
}

int main() {
    arranged();
    broken_up();
    growth();
    a_file();
    freertos_heaps();
    libc_heaps();
    zephyr_heaps();
    esp_idf_heaps();
    by_its_symbols();
    who_holds();
    while_it_runs();
    drawn();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

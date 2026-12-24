// A board's heap read through the debugger (heaptarget.hpp). The layouts are
// from the allocators' own sources: FreeRTOS's portable/MemMang/heap_1.c,
// 2, 4 and 5, newlib's _mallocr.c (dlmalloc) and nano-mallocr.c, picolibc's
// malloc.c, Zephyr's lib/heap/heap.h (sys_heap), and ESP-IDF's
// components/heap (heap_private.h, multi_heap.c, and TLSF's
// tlsf_block_functions.h).
#include "heaptarget.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace blit {

namespace {

// Python for gdb, printing the lines RtosLayout::read takes. A C library
// has no debug information as a rule: its variables are found as symbols
// alone. (The end of the heap is the firmware's own _sbrk's to keep, under
// one of the names it usually has.)
constexpr std::string_view kScript =
    "import gdb, re\n"
    "def T(ns):\n"
    "  for n in ns:\n"
    "    try:\n"
    "      return gdb.parse_and_eval('(%s*)0' % n).type.target().strip_typedefs()\n"
    "    except Exception:\n"
    "      pass\n"
    "def F(k, t, pre, base, d):\n"
    "  for f in t.fields():\n"
    "    if not hasattr(f, 'bitpos') or not f.name: continue\n"
    "    o = base + f.bitpos // 8\n"
    "    ft = f.type.strip_typedefs()\n"
    "    print('T %s %s %d %d' % (k, pre + f.name, o, ft.sizeof))\n"
    "    if d < 2 and ft.code == gdb.TYPE_CODE_STRUCT: F(k, ft, pre + f.name + '.', o, d + 1)\n"
    "for k, ns in (('block', ('BlockLink_t', 'struct A_BLOCK_LINK')), ('hregion', ('HeapRegion_t', 'struct HeapRegion')),"
    " ('zkheap', ('struct k_heap',)), ('zsysheap', ('struct sys_heap',)), ('zheap', ('struct z_heap',)),"
    " ('idfheap', ('struct heap_t_',)), ('multiheap', ('struct multi_heap_info',)), ('tlsf', ('control_t',))):\n"
    "  t = T(ns)\n"
    "  if t is None or t.code != gdb.TYPE_CODE_STRUCT: continue\n"
    "  print('Z %s %d' % (k, t.sizeof))\n"
    "  F(k, t, '', 0, 0)\n"
    "for n in ('xStart', 'pxEnd', 'xEnd', 'ucHeap', 'xNextFreeByte', 'xHeapCanary', 'xMinimumEverFreeBytesRemaining', 'xNumberOfSuccessfulAllocations',"
    " 'xNumberOfSuccessfulFrees', '__malloc_av_', '__malloc_sbrk_base', '__malloc_free_list', '__malloc_sbrk_start', '__malloc_sbrk_top', 'registered_heaps'):\n"
    "  try:\n"
    "    s = gdb.lookup_global_symbol(n) or gdb.lookup_static_symbol(n)\n"
    "    if s is not None and s.is_variable: print('S %s %d %d' % (n, int(s.value().address), s.value().type.sizeof))\n"
    "    elif s is None: print('S %s %d 0' % (n, int(gdb.parse_and_eval('(unsigned long)&' + n))))\n"
    "  except Exception:\n"
    "    pass\n"
    "for n in ('__sbrk_heap_end', 'heap_end', '_sbrk::heap_end', '_sbrk_r::heap_end', 'sbrk::heap_end', \"'heap_end.0'\", \"'heap_end.1'\", 'curbrk', '_sbrk::curbrk', '_sbrk::brk', 'sbrk::brk'):\n"
    "  try:\n"
    "    print('S heap_end %d 0' % int(gdb.parse_and_eval('(unsigned long)&' + n)))\n"
    "    break\n"
    "  except Exception:\n"
    "    pass\n"
    // (The variables of a type, an array's elements one by one.)
    "def O(k, ty, tags):\n"
    "  out = gdb.execute('info variables -q -t ' + ty, to_string=True)\n"
    "  for n, c in sorted(set(re.findall(r'(\\w+)(?:\\[(\\d*)\\])?;$', out, re.M))):\n"
    "    for s in list(gdb.lookup_static_symbols(n)) + [gdb.lookup_global_symbol(n)]:\n"
    "      if s is None or not s.is_variable: continue\n"
    "      t = s.value().type.strip_typedefs()\n"
    "      if t.code == gdb.TYPE_CODE_ARRAY: t = t.target().strip_typedefs()\n"
    "      if t.tag not in tags: continue\n"
    "      print('O %s %d %s' % (k, int(s.value().address), n))\n"
    "for k, ty, tags in (('hregion', 'HeapRegion_t', ('HeapRegion', None)), ('zkheap', 'k_heap', ('k_heap',)), ('zsysheap', 'sys_heap', ('sys_heap',))):\n"
    "  try:\n"
    "    O(k, ty, tags)\n"
    "  except Exception:\n"
    "    pass\n"
    "print('P %d' % gdb.lookup_type('void').pointer().sizeof)\n";

constexpr size_t kMostBlocks = 1 << 20;

u64 up(u64 x, u64 align) { return (x + align - 1) / align * align; }

std::string hex_of(u64 x) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(x));
    return b;
}

}  // namespace

// What an allocator's walk reads with and adds to.
struct HeapWalk {
    const RtosLayout& l;
    RtosMemory& m;
    HeapView& v;
    u32 ptr;
    bool complete = true;  // (nothing was wanted that is not held)

    // The bytes read ahead at a header, so that a chain of small blocks does
    // not take a read each: more of a larger arena, just the header where
    // the blocks are large.
    u64 ahead = RtosMemory::kBlock;
    void ahead_for(u64 arena, u64 blocks, u64 bytes) {
        ahead = blocks >= 16 && bytes / blocks >= 4096 ? RtosMemory::kBlock : std::clamp<u64>(arena / 64, 1024, 65536);
    }

    std::optional<u64> word(u64 addr, u64 size) {
        std::string b;
        if (!m.read(addr, size, &b)) {
            complete = false;
            return std::nullopt;
        }
        u64 x = 0;
        for (u64 i = size; i-- > 0;) x = x << 8 | static_cast<u8>(b[i]);
        return x;
    }
    // (In an arena that ends at `end`.)
    // (In an arena that ends at `end`. All ones where memory cannot be
    // read: no size, so the chain is lost there.)
    std::optional<u64> header(u64 addr, u64 size, u64 end) {
        std::string b;
        if (m.read(addr, size, &b)) return word(addr, size);
        if (m.held(addr, size)) return ~0ull;
        complete = false;
        if (addr < end) (void)m.read(addr, std::min(ahead, end - addr), &b);
        return std::nullopt;
    }
    // A variable's value (nothing: the build has none, or it is not read yet).
    std::optional<u64> var(std::string_view name) {
        const RtosField* s = l.symbol(name);
        return s ? word(s->off, s->size && s->size <= 8 ? s->size : ptr) : std::nullopt;
    }
    void say(const std::string& note, bool bad = false) {
        if (v.note.find(note) == std::string::npos) v.note += (v.note.empty() ? "" : "; ") + note;
        v.broken |= bad;
    }

    // Blocks one after another from `at`: `next` says a block's size and
    // whether it is held; until `end`, or (`end` 0) until it says a size of 0.
    enum Chain : u8 { kDone, kNeeds, kLost };
    struct Next {
        u64 size = 0;
        bool held = false;
    };
    Chain chain(u64* at, u64 end, u64 most, const std::function<std::optional<Next>(u64)>& next, std::vector<HeapBlock>* out) {
        u64 bytes = 0;
        const u64 from = *at;
        for (size_t n = 0; n < kMostBlocks; ++n) {
            if (end && *at == end) return kDone;
            ahead_for(end ? end - from : most, n, bytes);
            const std::optional<Next> b = next(*at);
            if (!b) return kNeeds;
            if (!b->size) return end ? kLost : kDone;
            if (b->size > most || *at + b->size < *at || (end && *at + b->size > end)) return kLost;
            if (b->held) out->push_back({.at = *at, .size = b->size});
            *at += b->size, bytes += b->size;
        }
        return kLost;
    }
    // An arena walked: its blocks and holes; where the chain was lost, it
    // ends there, and the note says so.
    void add(HeapArena a, std::vector<HeapBlock> blocks, Chain how, u64 at) {
        if (how == kNeeds) return;
        if (how == kLost) {
            say(a.name + ": the header at " + hex_of(at) + " is no block's: written over, by the block before it as a rule", true);
            a.hi = std::max(at, a.lo);
        }
        v.arenas.push_back(std::move(a));
        v.blocks.insert(v.blocks.end(), blocks.begin(), blocks.end());
    }
};

namespace {

// ---------------------------------------------------------------- FreeRTOS

struct FreeRtosLink {
    u64 next_off, size_off, size_len, bytes, held, canary;
};
FreeRtosLink link_of(HeapWalk& w) {
    const RtosField *nf = w.l.field("block", "pxNextFreeBlock"), *sz = w.l.field("block", "xBlockSize");
    FreeRtosLink k{nf ? nf->off : 0, sz ? sz->off : w.ptr, sz ? std::min<u64>(sz->size, 8) : w.ptr, 2 * w.ptr, 0, 0};
    if (const auto t = w.l.type_size.find("block"); t != w.l.type_size.end()) k.bytes = t->second;
    k.held = k.size_len ? 1ull << (8 * k.size_len - 1) : 0;
    if (w.l.symbol("xHeapCanary")) k.canary = w.var("xHeapCanary").value_or(0);  // (each pointer XORed with it: configENABLE_HEAP_PROTECTOR)
    return k;
}

// The blocks of the free list, from xStart until `stop`.
std::optional<std::set<u64>> free_list(HeapWalk& w, const FreeRtosLink& k, u64 stop) {
    std::set<u64> out;
    std::optional<u64> p = w.word(w.l.symbol("xStart")->off + k.next_off, w.ptr);
    w.ahead = 1024;
    while (p && *p != ~0ull) {
        const u64 at = *p ^ k.canary;
        if (!at || at == stop || out.size() >= kMostBlocks || !out.insert(at).second) return out;
        p = w.header(at + k.next_off, w.ptr, at + w.ahead);
    }
    return p ? std::optional(std::move(out)) : std::nullopt;
}

void freertos_counts(HeapWalk& w) {
    if (const auto n = w.var("xMinimumEverFreeBytesRemaining")) w.v.least_free = static_cast<i64>(*n);
    if (const auto n = w.var("xNumberOfSuccessfulAllocations")) w.v.made = static_cast<i64>(*n);
    if (const auto n = w.var("xNumberOfSuccessfulFrees")) w.v.freed = static_cast<i64>(*n);
}

bool freertos_there(const RtosLayout& l) { return (l.symbol("xStart") && (l.symbol("pxEnd") || l.symbol("xEnd"))) || (l.symbol("xNextFreeByte") && l.symbol("ucHeap")); }

// The alignments a port may have (portBYTE_ALIGNMENT: it is not kept in the
// firmware): the one whose chain of blocks comes out right is it.
constexpr u64 kAligns[] = {8, 16, 32, 4};

// heap_4: one array, every block in it with a header, the top bit of its
// size set while it is held, up to pxEnd. heap_2: the same with xEnd a
// variable, the array's end known by its size, and in FreeRTOS before 10.6
// no bit: held is what the free list does not have.
void freertos_array(HeapWalk& w, bool two) {
    const FreeRtosLink k = link_of(w);
    const RtosField* heap = w.l.symbol("ucHeap");
    HeapArena a{.name = two ? "FreeRTOS heap_2" : "FreeRTOS heap_4", .lo = up(heap->off, 8), .hi = heap->off + heap->size};
    std::optional<std::set<u64>> free;
    u64 end = 0;
    if (two) {
        free = free_list(w, k, w.l.symbol("xEnd")->off);
        if (!free) return;
        const std::optional<u64> first = w.word(w.l.symbol("xStart")->off + k.next_off, w.ptr);
        if (first && !*first) return w.v.arenas.push_back(a);  // (nothing allocated yet: it is made ready at the first)
    } else {
        const std::optional<u64> e = w.var("pxEnd");
        if (!e) return;
        if (!*e) return w.v.arenas.push_back(a);
        end = *e;
    }
    HeapWalk::Chain best = HeapWalk::kNeeds;
    std::vector<HeapBlock> blocks;
    u64 at = 0, lo = 0, tried = 0;
    for (const u64 align : kAligns) {
        const u64 start = up(heap->off, align), stop = two ? start + heap->size - align : end;
        if (tried && start == lo && !two) continue;
        std::vector<HeapBlock> got;
        std::set<u64> loose;
        u64 p = start;
        bool any_bit = false;
        const HeapWalk::Chain how = w.chain(&p, stop, heap->size, [&](u64 b) -> std::optional<HeapWalk::Next> {
            const std::optional<u64> size = w.header(b + k.size_off, k.size_len, stop);
            if (!size) return std::nullopt;
            const bool bit = *size & k.held;
            any_bit |= bit;
            const bool held = bit || (two && !free->contains(b));
            if (held && !bit) loose.insert(b);
            return HeapWalk::Next{*size & ~k.held, held};
        }, &got);
        if (how == HeapWalk::kNeeds) return;
        if (any_bit) std::erase_if(got, [&](const HeapBlock& b) { return loose.contains(b.at); });
        if (!tried++ || how == HeapWalk::kDone) best = how, blocks = std::move(got), at = p, lo = start, end = stop, a.ahead = static_cast<u32>(up(k.bytes, align));
        if (how == HeapWalk::kDone) break;
    }
    a.lo = lo, a.hi = end;
    w.add(std::move(a), std::move(blocks), best, at);
}

// heap_5: regions given at run time, each ending in a block of size 0. They
// are the firmware's array of HeapRegion_t where it is a variable; without
// one, only what comes after each region's first free block can be told.
void freertos_regions(HeapWalk& w) {
    const FreeRtosLink k = link_of(w);
    const std::optional<u64> last = w.var("pxEnd");
    if (!last) return;
    if (!*last) return w.say("FreeRTOS heap_5: no regions yet (vPortDefineHeapRegions has not run)");
    const auto header = [&](u64 b) -> std::optional<HeapWalk::Next> {
        const std::optional<u64> size = w.header(b + k.size_off, k.size_len, *last);
        if (!size) return std::nullopt;
        return HeapWalk::Next{*size & ~k.held, (*size & k.held) != 0};
    };
    size_t n = 0;
    const auto region = [&](u64 lo, u64 most, bool sure) -> std::optional<u64> {
        HeapArena a{.name = "FreeRTOS heap_5, region " + std::to_string(++n), .lo = lo, .hi = lo, .ahead = static_cast<u32>(up(k.bytes, 8))};
        std::vector<HeapBlock> blocks;
        u64 at = lo;
        const HeapWalk::Chain how = w.chain(&at, 0, most, header, &blocks);
        if (how == HeapWalk::kNeeds || (how == HeapWalk::kLost && !sure)) return std::nullopt;
        a.hi = at;
        w.add(std::move(a), std::move(blocks), how, at);
        return at;
    };
    const RtosField *start = w.l.field("hregion", "pucStartAddress"), *size = w.l.field("hregion", "xSizeInBytes");
    const auto step = w.l.type_size.find("hregion");
    std::set<u64> done;
    if (start && size && step != w.l.type_size.end())
        for (const RtosObject& o : w.l.objects) {
            if (o.kind != "hregion") continue;
            for (u64 i = 0; i < 64; ++i) {
                const std::optional<u64> lo = w.word(o.addr + i * step->second + start->off, w.ptr), len = w.word(o.addr + i * step->second + size->off, std::min<u64>(size->size, 8));
                if (!lo || !len || !*len) break;
                if (done.insert(*lo).second) (void)region(up(*lo, 8), *len, true);
            }
        }
    if (!w.complete || !done.empty()) return;
    const std::optional<u64> first = w.word(w.l.symbol("xStart")->off + k.next_off, w.ptr);
    u64 at = first ? *first ^ k.canary : 0;
    for (int i = 0; at && at != *last && i < 64; ++i) {
        const std::optional<u64> end = region(at, 1ull << 30, false);
        if (!end || *end == *last) break;
        const std::optional<u64> next = w.word(*end + k.next_off, w.ptr);
        at = next ? *next ^ k.canary : 0;
    }
    w.say("FreeRTOS heap_5: its regions are in no variable, so what is held before each one's first free block is not shown");
}

void freertos_walk_heap(HeapWalk& w) {
    freertos_counts(w);
    if (!w.l.symbol("xStart")) {
        const RtosField* heap = w.l.symbol("ucHeap");
        const std::optional<u64> next = w.var("xNextFreeByte");
        if (!next) return;
        HeapArena a{.name = "FreeRTOS heap_1", .lo = up(heap->off, 8), .hi = heap->off + heap->size};
        if (*next) w.v.blocks.push_back({.at = a.lo, .size = std::min(*next, a.hi - a.lo)});
        w.v.arenas.push_back(std::move(a));
        return w.say("heap_1 never frees and keeps no blocks: all it has given out is one");
    }
    if (!w.l.symbol("ucHeap")) return freertos_regions(w);
    freertos_array(w, w.l.symbol("xEnd") && !w.l.symbol("pxEnd"));
}

// ---------------------------------------------------------------- the C libraries

// newlib's own (dlmalloc): a chunk's size with a bit that says whether the
// one before it is held, up to the top chunk, the rest not handed out yet.
bool newlib_there(const RtosLayout& l) { return l.symbol("__malloc_av_") && l.symbol("__malloc_sbrk_base"); }
void newlib_walk(HeapWalk& w) {
    const std::optional<u64> base = w.word(w.l.symbol("__malloc_sbrk_base")->off, w.ptr), top = w.word(w.l.symbol("__malloc_av_")->off + 2 * w.ptr, w.ptr);
    if (!base || !top) return;
    const u64 none = w.ptr == 8 ? ~0ull : (1ull << (8 * w.ptr)) - 1;
    if (*base == none || !*base) return w.say("newlib's malloc: nothing allocated yet");
    const std::optional<u64> rest = w.word(*top + w.ptr, w.ptr);
    if (!rest) return;
    HeapArena a{.name = "newlib malloc", .lo = *base, .hi = *top + (*rest & ~7ull), .ahead = 2 * w.ptr};
    HeapWalk::Chain best = HeapWalk::kLost;
    std::vector<HeapBlock> blocks;
    u64 at = 0;
    for (const u64 align : {u64{8}, u64{16}}) {
        const u64 start = up(*base + 2 * w.ptr, align) - 2 * w.ptr;
        if (align == 16 && start == a.lo) break;
        std::vector<HeapBlock> got;
        u64 p = start;
        const HeapWalk::Chain how = w.chain(&p, *top, *top - start + 1, [&](u64 b) -> std::optional<HeapWalk::Next> {
            const std::optional<u64> size = w.header(b + w.ptr, w.ptr, a.hi);
            if (!size) return std::nullopt;
            const u64 n = *size & ~7ull;
            if (!n || b + n > *top) return HeapWalk::Next{};
            const std::optional<u64> after = w.header(b + n + w.ptr, w.ptr, a.hi);
            if (!after) return std::nullopt;
            return HeapWalk::Next{n, (*after & 1) != 0};
        }, &got);
        if (how == HeapWalk::kNeeds) return;
        if (align == 8 || how == HeapWalk::kDone) best = how, blocks = std::move(got), at = p, a.lo = start;
        if (how == HeapWalk::kDone) break;
    }
    w.add(std::move(a), std::move(blocks), best, at);
}

// The chunks of a list, each one's `next` so far into it.
std::optional<std::set<u64>> chunk_list(HeapWalk& w, u64 first, u64 next_off) {
    std::set<u64> out;
    std::optional<u64> p = first;
    w.ahead = 1024;
    while (p && *p && *p != ~0ull && out.size() < kMostBlocks && out.insert(*p).second) p = w.header(*p + next_off, w.ptr, *p + w.ahead);
    return p ? std::optional(std::move(out)) : std::nullopt;
}

// newlib-nano: a chunk's size at its start, held or not said by the free
// list alone. Where it ends is the firmware's _sbrk's to know: its variable,
// or else the first word past the last free chunk that is no size.
bool nano_there(const RtosLayout& l) { return l.symbol("__malloc_free_list") && l.symbol("__malloc_sbrk_start") && !l.symbol("__malloc_sbrk_top"); }
void nano_walk(HeapWalk& w) {
    const std::optional<u64> start = w.word(w.l.symbol("__malloc_sbrk_start")->off, w.ptr), first = w.word(w.l.symbol("__malloc_free_list")->off, w.ptr);
    if (!start || !first) return;
    if (!*start) return w.say("newlib-nano's malloc: nothing allocated yet");
    const std::optional<std::set<u64>> free = chunk_list(w, *first, w.ptr);
    if (!free) return;
    HeapArena a{.name = "newlib-nano malloc", .lo = up(*start, w.ptr), .ahead = w.ptr, .align = 2 * w.ptr};
    u64 end = 0;
    if (w.l.symbol("heap_end")) {
        const std::optional<u64> e = w.word(w.l.symbol("heap_end")->off, w.ptr);
        if (!e) return;
        if (*e > a.lo && *e - a.lo < 1ull << 30) end = *e;
    }
    const u64 last = free->empty() ? 0 : *free->rbegin();
    const auto next = [&](u64 b) -> std::optional<HeapWalk::Next> {
        const std::optional<u64> size = w.header(b, w.ptr, end ? end : b + 4096);
        if (!size) return std::nullopt;
        if (*size % w.ptr || *size < 2 * w.ptr) return HeapWalk::Next{};
        return HeapWalk::Next{*size, !free->contains(b)};
    };
    std::vector<HeapBlock> blocks;
    u64 at = a.lo;
    HeapWalk::Chain how = w.chain(&at, end, end ? end - a.lo : 1ull << 24, next, &blocks);
    if (!end && how != HeapWalk::kNeeds) {
        how = at > last ? HeapWalk::kDone : HeapWalk::kLost;
        w.say("newlib-nano's malloc: where it ends is not kept, and is taken to be the first word that is no block's");
    }
    a.hi = end ? end : at;
    w.add(std::move(a), std::move(blocks), how, at);
}

// picolibc: nano's, with its end kept, a list that points past each size,
// and in later ones the size's lowest bit set while it is free.
bool pico_there(const RtosLayout& l) { return l.symbol("__malloc_free_list") && l.symbol("__malloc_sbrk_start") && l.symbol("__malloc_sbrk_top"); }
void pico_walk(HeapWalk& w) {
    const std::optional<u64> start = w.word(w.l.symbol("__malloc_sbrk_start")->off, w.ptr), top = w.word(w.l.symbol("__malloc_sbrk_top")->off, w.ptr),
                             first = w.word(w.l.symbol("__malloc_free_list")->off, w.ptr);
    if (!start || !top || !first) return;
    if (!*start) return w.say("picolibc's malloc: nothing allocated yet");
    const std::optional<std::set<u64>> free = chunk_list(w, *first, 0);
    if (!free) return;
    HeapArena a{.name = "picolibc malloc", .lo = *start, .hi = *top, .ahead = w.ptr};
    std::vector<HeapBlock> blocks;
    u64 at = a.lo;
    const HeapWalk::Chain how = w.chain(&at, *top, *top - *start, [&](u64 b) -> std::optional<HeapWalk::Next> {
        const std::optional<u64> size = w.header(b, w.ptr, *top);
        if (!size) return std::nullopt;
        return HeapWalk::Next{*size & ~1ull, !(*size & 1) && !free->contains(b + w.ptr)};
    }, &blocks);
    w.add(std::move(a), std::move(blocks), how, at);
}

// ---------------------------------------------------------------- Zephyr

// sys_heap: the memory in chunks of 8 bytes, a chunk's size in them with
// its lowest bit set while it is held, in halfwords in a heap of up to
// 0x7fff chunks on a 32-bit processor (unless it is built for large ones
// only, or small: the way that comes out right is it), else in words. The
// first is the heap's own structure, the last (end_chunk) ends it.
bool zephyr_there(const RtosLayout& l) {
    return std::ranges::any_of(l.objects, [](const RtosObject& o) { return o.kind == "zkheap" || o.kind == "zsysheap"; });
}
void zephyr_walk_heap(HeapWalk& w) {
    const RtosField* end_field = w.l.field("zheap", "end_chunk");
    std::set<u64> done;
    for (const RtosObject& o : w.l.objects) {
        const RtosField* f = o.kind == "zkheap" ? w.l.field("zkheap", "heap.heap") : o.kind == "zsysheap" ? w.l.field("zsysheap", "heap") : nullptr;
        if (!f) continue;
        const std::optional<u64> h = w.word(o.addr + f->off, w.ptr);
        if (!h) continue;
        if (!*h || !done.insert(*h).second) continue;  // (not made ready yet)
        const std::optional<u64> end = w.word(*h + (end_field ? end_field->off : 8), 4);
        if (!end) continue;
        const bool large = w.ptr > 4 || *end > 0x7fff;
        HeapWalk::Chain best = HeapWalk::kLost;
        std::vector<HeapBlock> blocks;
        HeapArena a{.name = "Zephyr " + o.name, .hi = *h + 8 * *end};
        u64 at = 0;
        for (const bool wide : {large, !large}) {
            const u64 field = wide ? 4 : 2;
            const auto next = [&](u64 b) -> std::optional<HeapWalk::Next> {
                const std::optional<u64> v = w.header(b + field, field, a.hi);
                if (!v) return std::nullopt;
                return HeapWalk::Next{8 * (*v >> 1), (*v & 1) != 0};
            };
            const std::optional<HeapWalk::Next> own = next(*h);
            if (!own) return;
            std::vector<HeapBlock> got;
            u64 p = *h + own->size;
            const HeapWalk::Chain how = own->size && p <= a.hi ? w.chain(&p, a.hi, a.hi - *h, next, &got) : HeapWalk::kLost;
            if (how == HeapWalk::kNeeds) return;
            if (wide == large || how == HeapWalk::kDone) best = how, blocks = std::move(got), at = p, a.lo = std::min(*h + own->size, a.hi), a.ahead = wide ? 8 : 4;
            if (how == HeapWalk::kDone) break;
        }
        w.add(std::move(a), std::move(blocks), best, at);
    }
}

// ---------------------------------------------------------------- ESP-IDF

// multi_heap: a list of regions, each its own structure, then TLSF's (whose
// `size` says how long it is; before ESP-IDF 5 it is as long as its type),
// then the blocks: a size without its own word, the lowest bit set while it
// is free and the next while the one before is, until one of size 0.
bool idf_there(const RtosLayout& l) { return l.symbol("registered_heaps") && l.field("idfheap", "heap") && l.field("multiheap", "heap_data"); }
void idf_walk(HeapWalk& w) {
    const RtosField *heap = w.l.field("idfheap", "heap"), *next = w.l.field("idfheap", "next.sle_next"), *last = w.l.field("idfheap", "end");
    const RtosField *data = w.l.field("multiheap", "heap_data"), *least = w.l.field("multiheap", "minimum_free_bytes"), *size = w.l.field("tlsf", "size");
    const auto type = w.l.type_size.find("tlsf");
    if (!next || !last) return;
    if (type == w.l.type_size.end()) return w.say("ESP-IDF's heap: the chip's ROM has its code, whose structures gdb cannot see here (CONFIG_HEAP_TLSF_USE_ROM_IMPL)");
    std::set<u64> done;
    std::optional<u64> h = w.word(w.l.symbol("registered_heaps")->off, w.ptr);
    for (int n = 0; h && *h && n < 256 && done.insert(*h).second; h = w.word(*h + next->off, w.ptr)) {
        const std::optional<u64> multi = w.word(*h + heap->off, w.ptr), hi = w.word(*h + last->off, w.ptr);
        if (!multi || !hi || !*multi) continue;  // (0: given to the program by nothing yet)
        const std::optional<u64> control = w.word(*multi + data->off, w.ptr);
        if (!control) continue;
        const std::optional<u64> own = size ? w.word(*control + size->off, w.ptr) : type->second;
        if (!own) continue;
        if (least)
            if (const std::optional<u64> x = w.word(*multi + least->off, w.ptr)) w.v.least_free = std::max<i64>(w.v.least_free, 0) + static_cast<i64>(*x);
        HeapArena a{.name = "ESP-IDF heap " + std::to_string(++n), .lo = *control + *own, .hi = *hi, .ahead = w.ptr};
        std::vector<HeapBlock> blocks;
        u64 at = a.lo;
        const HeapWalk::Chain how = w.chain(&at, 0, *hi > a.lo ? *hi - a.lo : 0, [&](u64 b) -> std::optional<HeapWalk::Next> {
            const std::optional<u64> v = w.header(b, w.ptr, *hi);
            if (!v) return std::nullopt;
            const u64 bytes = *v & ~3ull;
            return HeapWalk::Next{bytes ? bytes + w.ptr : 0, !(*v & 1)};
        }, &blocks);
        if (how == HeapWalk::kDone) a.hi = at;
        w.add(std::move(a), std::move(blocks), how, at);
    }
}

constexpr HeapAllocator kAllocators[] = {
    {"FreeRTOS", "xStart xNextFreeByte", freertos_there, freertos_walk_heap},
    {"newlib", "__malloc_av_", newlib_there, newlib_walk},
    {"newlib-nano", "__malloc_free_list", nano_there, nano_walk},
    {"picolibc", "__malloc_free_list", pico_there, pico_walk},
    {"Zephyr's sys_heap", "_kernel", zephyr_there, zephyr_walk_heap},
    {"ESP-IDF's multi_heap", "registered_heaps", idf_there, idf_walk},
};

// Who holds each block: what the kernel's lists say it is, else its size.
void name_blocks(HeapView* v, const RtosView& kernel) {
    std::map<u64, std::string> known;
    for (const RtosTask& t : kernel.tasks) {
        const std::string who = t.name.empty() ? hex_of(t.tcb) : t.name;
        if (t.stack) known[t.stack] = who + "'s stack";
        known[t.tcb] = who + "'s control block";
    }
    for (const RtosQueue& q : kernel.queues) known[q.addr] = q.kind + " " + (q.name.empty() ? hex_of(q.addr) : q.name);
    std::map<std::string, u32, std::less<>> groups;
    for (const HeapArena& a : v->arenas)
        for (size_t i = a.first; i < a.first + a.count; ++i) {
            HeapBlock& b = v->blocks[i];
            const auto k = known.lower_bound(b.at);
            const std::string name = k != known.end() && k->first < b.at + b.size ? k->second : "blocks of " + std::to_string(b.size) + " B";
            const auto [g, fresh] = groups.try_emplace(name, static_cast<u32>(v->groups.size()));
            if (fresh) {
                HeapGroup& made = v->groups.emplace_back();
                made.key = made.place.name = name;
            }
            b.group = g->second;
        }
}

}  // namespace

std::span<const HeapAllocator> heap_allocators() { return kAllocators; }

std::string heap_layout_command() { return gdb_python_command(kScript); }

bool heap_in(const std::function<bool(std::string_view)>& has) {
    for (const HeapAllocator& a : kAllocators)
        for (std::string_view rest = a.signs; !rest.empty();) {
            const size_t end = std::min(rest.find(' '), rest.size());
            if (has(rest.substr(0, end))) return true;
            rest.remove_prefix(std::min(end + 1, rest.size()));
        }
    return false;
}

bool heap_known(const RtosLayout& layout) {
    return std::ranges::any_of(kAllocators, [&](const HeapAllocator& a) { return a.there(layout); });
}

bool heap_target_walk(const RtosLayout& layout, RtosMemory& memory, HeapView* v) {
    const u64 now = v->now, most = v->most;
    *v = {};
    v->now = now, v->most = most;
    v->title = "The board's heap";
    HeapWalk w{layout, memory, *v, layout.ptr};
    for (const HeapAllocator& a : kAllocators)
        if (a.there(layout)) {
            v->allocator += (v->allocator.empty() ? "" : " and ") + std::string(a.name);
            a.walk(w);
        }
    RtosView kernel;
    if (w.complete) {
        rtos_walk(layout, memory, &kernel, {.known = {}, .live = true});
        if (!memory.wanted().empty()) return false;
    }
    if (!w.complete && memory.wanted().empty()) w.say("part of what the allocator keeps could not be read", true);
    heap_arrange(v);
    name_blocks(v, kernel);
    const u64 kept = v->most;
    heap_arrange(v);  // (its groups' sums)
    v->most = kept;
    return memory.wanted().empty();
}

bool HeapLive::pass(const RtosRead& read, HeapView* v, std::string* why) {
    for (int tries = 0; tries < 4; ++tries) {
        memory_.again(tries == 0);
        if (!rtos_memory_pass(memory_, read, 4096, [&] { (void)heap_target_walk(layout_, memory_, v); }, why)) return false;
        if (!v->broken) break;
    }
    return true;
}

}  // namespace blit

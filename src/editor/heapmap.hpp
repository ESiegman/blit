#pragma once
// A heap as a map (heapmap.cpp): the memory an allocator has (its arenas),
// the blocks held in it, the holes between them, and who holds what. One
// model for every heap: a program's run with blit's allocator
// (heapfile.hpp), a board's, read through the debugger (heaptarget.hpp),
// and a GPU's at a time of its trace (gpumemory.hpp).
// From one read to the next: which blocks were there already, and whose
// share only grows. Pure; drawn by heapdraw.hpp, shown by
// src/app/appheapmap.cpp.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A block held, the allocator's own words about it included.
struct HeapBlock {
    u64 at = 0, size = 0;
    u64 asked = 0;  // the bytes asked for (0: the allocator does not keep it)
    u32 group = 0;  // who holds it: HeapView::groups
    u64 born = 0;   // when (ms, by the heap's clock); a board's: when it was first seen
};

// A stretch of memory the allocator has. `gap` bytes or fewer between two
// blocks are the allocator's own, more is a hole.
struct HeapArena {
    std::string name;
    u64 lo = 0, hi = 0;
    u32 gap = 0;
    u32 head = 0;        // before the first block, up to this many bytes are the allocator's own too
    u32 ahead = 0;       // where in a block the program's bytes begin,
    u32 align = 1;       // and the next address that divides by this
    bool apart = false;  // blocks each with memory of its own, side by side here: no holes
    // Worked out by heap_arrange:
    size_t first = 0, count = 0;    // its blocks
    u64 used = 0, free = 0, largest = 0;
    size_t holes = 0;
    // How broken up its free room is: the share of it outside the largest hole.
    double broken() const { return free ? 1 - static_cast<double>(largest) / static_cast<double>(free) : 0; }
};

struct HeapPlace {
    std::string name, file;
    u32 line = 0;
};

// Whose growth is seen over the reads so far (HeapTrend).
struct HeapGrowth {
    bool grows = false;
    i64 bytes = 0, count = 0;  // more now than at the first read kept
    u64 ms = 0;                // since then
};

// Who holds blocks: a line of the program, or where that is not known, the
// blocks of one size.
struct HeapGroup {
    std::string key;            // the same from read to read
    HeapPlace place;            // (name: always; file: "" not known)
    std::vector<HeapPlace> stack;
    size_t stacks = 0;          // the different call stacks in it
    u64 count = 0, bytes = 0;
    i64 made = -1, freed = -1;  // (-1: not known)
    HeapGrowth growth;
    std::string trend;          // its bytes over time, as block characters
};

struct HeapView {
    std::string title;      // "leaky (process 1234)", "The board's heap"
    std::string allocator;  // "glibc malloc", "FreeRTOS heap_4"
    std::vector<HeapArena> arenas;
    std::vector<HeapBlock> blocks;  // by address
    std::vector<HeapGroup> groups;
    u64 now = 0;            // ms, by the heap's clock
    u32 per_ms = 1;         // (the ticks of that clock in a ms, where it is finer: a GPU trace's, in us)
    u64 bytes = 0, most = 0;
    i64 made = -1, freed = -1;
    i64 least_free = -1;    // the least the allocator says was ever free
    bool ended = false;     // the program is gone: this is what it held
    std::string note;       // what is not known, or is wrong with it
    bool broken = false;    // (the note says something is wrong)
};

// Blocks put in order, those that overlap an earlier one dropped (read half
// changed), each arena's share worked out, and each group's sums. Blocks in
// none of the arenas are gathered in one of their own, `apart`.
void heap_arrange(HeapView* v);

// Where the program's bytes of a block begin.
inline u64 heap_data(const HeapArena& a, const HeapBlock& b) { return (b.at + a.ahead + a.align - 1) / a.align * a.align; }

// A hole, or where a block is not: what is at an address of an arena.
struct HeapSpot {
    const HeapBlock* block = nullptr;
    u64 lo = 0, hi = 0;  // the block's bounds, or the hole's
    u64 data = 0;        // the address the program has for it
};
HeapSpot heap_at(const HeapView& v, const HeapArena& a, u64 addr);

// Each group's bytes and blocks from read to read, thinned out as they
// become many. A group grows when what it holds kept rising to the end of
// what was seen and hardly ever fell: a leak does, and so does a cache still
// filling, which is why the page says "grows".
class HeapTrend {
public:
    // A read taken in: its groups' growth and trend filled in. With `ages`,
    // its blocks' first sight too (a board's allocator keeps no time).
    void take(HeapView* v, bool ages);
    // Its groups under other names (their sources' lines found since): what
    // each held before goes on under the new one. The same read, told both ways.
    void renamed(const HeapView& was, const HeapView& now);
    void clear() { *this = {}; }

private:
    struct Sample {
        u64 ms = 0, bytes = 0, count = 0;
    };
    struct Seen {
        std::vector<Sample> at;
        u64 turn = 0;
    };
    static constexpr size_t kMost = 96;
    std::map<std::string, Seen, std::less<>> groups_;
    std::map<u64, std::pair<u64, u64>> blocks_;  // (address → size, first seen)
    u64 turn_ = 0, first_ = 0;  // (reads taken in; when the first was)
};

// The order the page lists groups in: those that grow, then the largest.
std::vector<u32> heap_order(const HeapView& v);

// Sizes and times as the page writes them: "1.2 MB", "640 B"; "12.4 s", "2 min 5 s".
std::string heap_bytes(u64 n);
std::string heap_time(u64 t, u32 per_ms = 1);
// The page's first lines: what heap this is, what it holds, and how broken
// up its free room is.
std::vector<std::string> heap_lines(const HeapView& v);
std::string heap_arena_words(const HeapArena& a);
// Who keeps growing, the most first ("": nobody does).
std::string heap_growth_words(const HeapView& v);
// A group's row, in columns (held, blocks, made and freed or grown), under
// the names heap_columns gives.
std::string heap_columns(const HeapView& v);
std::string heap_group_words(const HeapView& v, const HeapGroup& g);
// What is at an address, in a line.
std::string heap_spot_words(const HeapView& v, const HeapSpot& s);

}  // namespace blit

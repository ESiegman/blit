#pragma once
// A heap's map kept as a file, and two compared (heapkept.cpp): what a
// program run with blit's allocator held at its last read (heapmap.hpp's
// HeapView: every block, and who held it), with the run it is of, in a form
// of blit's own; and by holder, what one map has more or less of than
// another. Pure; src/app/appheapkept.cpp keeps and shows them.
//
// The file begins with its version in words. A later form gets a number of
// its own, and its reader goes on reading this one.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "heapmap.hpp"
#include "numberchange.hpp"

namespace blit {

struct HeapKeptMap {
    HeapView view;
    std::string command, dir;  // what was run, and where
    i64 started = 0;           // (ms since 1970)
    std::string how;           // how it ended: "exit status 1" ("": well)
};

std::string heap_kept_text(const HeapKeptMap& m);
// False, and why, where it is not one, was cut short or is damaged: what it
// says of itself is not believed (a project's state can be in its own folder).
bool heap_kept_read(std::string_view text, HeapKeptMap* out, std::string* why);
inline constexpr u64 kHeapKeptMost = 512ull << 20;  // (a file larger than this is not read: four million blocks take about 60 MB)

// A holder in either of two maps.
struct HeapChange {
    HeapPlace place;             // as the later has it, else the earlier
    u32 line_was = 0;            // its line in the earlier, where that was another (0: it was not)
    u64 bytes_was = 0, bytes = 0, count_was = 0, count = 0;
    bool grows = false;          // it kept growing in the later run
    NumberVerdict verdict = NumberVerdict::kSame;  // (number_change's, of its bytes; of its blocks where those are the same)
};
struct HeapDiff {
    std::vector<HeapChange> rows;  // who keeps growing, then who changed the most, then the rest by what they hold
    u64 bytes_was = 0, bytes = 0, count_was = 0, count = 0;
};
// Holders are the same by function, file and line; one of a function with one
// left over on each side too, as its line moves when the file is edited.
HeapDiff heap_diff(const HeapView& before, const HeapView& now);

std::string heap_blocks(u64 n);  // "1 block", "14,020 blocks"

// Its page: what it came to, the columns' names, and a holder's row.
std::string heap_diff_sum(const HeapDiff& d);
std::string heap_diff_columns();
std::string heap_diff_words(const HeapChange& c);

// A map's lines without the picture: what it holds, and its first holders (a run's output as it is kept).
std::string heap_kept_log(const HeapView& v, size_t holders);

}  // namespace blit

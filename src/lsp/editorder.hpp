#pragma once
// A language server's edits of one text put in the order they are made in:
// what the protocol says of several at one place, wherever they are applied
// (an open tab, a file, a completion's imports).
#include <algorithm>
#include <vector>

#include "common.hpp"

namespace blit {

// Edits (each with start and end, bytes of the text as it was) from the
// first to the last: those put in at one place in the order given, and
// before what is replaced from that place on. One that overlaps one before
// it is left out. Made from the last to the first, or copied out from the
// first to the last, each finds its place as it was.
template <class T>
void edits_in_order(std::vector<T>* edits) {
    std::ranges::stable_sort(*edits, [](const T& a, const T& b) { return a.start != b.start ? a.start < b.start : a.start == a.end && b.start != b.end; });
    u64 floor = 0;
    std::erase_if(*edits, [&](const T& e) {
        if (e.start < floor || e.end < e.start) return true;
        floor = e.end;
        return false;
    });
}

}  // namespace blit

#include "proflanes.hpp"

#include <algorithm>

#include "profile.hpp"

namespace blit {

bool ProfLanes::update(const std::shared_ptr<Profile>& p, u32 cols) {
    cols = std::max<u32>(1, cols);
    if (cols == cols_ && p && of_.lock() == p) return false;
    of_ = p, cols_ = cols;
    span = 0, heap_peak = 0;
    ids.clear(), lanes.clear(), most.clear(), heap.clear();
    if (!p) return true;
    auto column = [cols](double t, double of) { return std::min<u32>(cols - 1, static_cast<u32>(std::max(0.0, t / of) * static_cast<double>(cols))); };
    if (p->timeline.size() > 1)
        for (const Profile::Sample& s : p->timeline) span = std::max(span, s.t);
    if (span > 0) {
        for (size_t k = 0; k < p->by_thread.size() && k < kMost; ++k) ids.push_back(p->by_thread[k].id);
        lanes.assign(ids.size(), std::vector<u64>(cols, 0));
        for (const Profile::Sample& s : p->timeline)
            if (const auto lane = std::ranges::find(ids, s.thread); lane != ids.end()) lanes[static_cast<size_t>(lane - ids.begin())][column(s.t, span)] += s.w;
        for (const std::vector<u64>& l : lanes) most.push_back(std::ranges::max(l));
    }
    double heap_span = 0;
    if (p->heap.size() > 1)
        for (const Profile::HeapPoint& pt : p->heap) heap_span = std::max(heap_span, pt.t), heap_peak = std::max(heap_peak, pt.bytes);
    if (heap_span > 0 && heap_peak) {
        heap.assign(cols, 0);
        for (size_t k = 0; k < p->heap.size(); ++k) {  // (held from each point to the next)
            const double a = p->heap[k].t, b = k + 1 < p->heap.size() ? p->heap[k + 1].t : a;
            for (u32 c = column(a, heap_span), end = column(b, heap_span); c <= end; ++c) heap[c] = std::max(heap[c], p->heap[k].bytes);
        }
    }
    return true;
}

ProfRows prof_rows(u32 rows, u32 above, u32 lanes, bool heap) {
    ProfRows out;
    u32 spare = rows > above + 4 ? rows - above - 4 : 0;  // (the crumbs' row is the last of `above`)
    out.heap = heap && spare > 0;
    if (out.heap) --spare;
    out.lanes = std::min(lanes, spare);
    out.crumb = above - 1 + out.lanes + (out.heap ? 1 : 0);
    out.flame = out.crumb + 1;
    // (The list gives up rows before the graph has fewer than four.)
    u32 list = std::min<u32>(8, rows / 3);
    while (list > 2 && rows < out.flame + list + 3 + 4) --list;
    const u32 left = rows > out.flame ? rows - out.flame : 0;
    out.room = std::min(left, left > list + 6 ? left - list - 3 : 3u);
    return out;
}

}  // namespace blit

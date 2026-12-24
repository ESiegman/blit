#pragma once
// The Profile tab's lanes and rows, worked out from its profile: how much
// each thread ran in each stretch of time and the heap in use through it
// (ProfLanes: read from the samples once for a width, since a recording has
// hundreds of thousands and the tab is laid out again at every frame the
// mouse crosses), and which rows of the pane each part has (prof_rows).
#include <memory>
#include <vector>

#include "common.hpp"

namespace blit {

struct Profile;

struct ProfLanes {
    static constexpr size_t kMost = 6;  // (the heaviest threads have a lane)

    double span = 0;                      // the last sample's time, in seconds (0: no timeline)
    std::vector<u64> ids;                 // the lanes' threads
    std::vector<std::vector<u64>> lanes;  // each one's weight, by column
    std::vector<u64> most;                // each lane's most in a column
    std::vector<u64> heap;                // the most of the heap in use, by column (empty: not known)
    u64 heap_peak = 0;

    // Those of p in `cols` columns: the samples are read only for another
    // profile or another width. True if they were.
    bool update(const std::shared_ptr<Profile>& p, u32 cols);

private:
    std::weak_ptr<Profile> of_;
    u32 cols_ = 0;
};

// A pane's rows, `above` of them the heading's and its note's: the lanes
// under those (fewer of them in a short pane: they give up rows before the
// flame graph has fewer than four), the crumbs, the flame graph (its first
// row, and the most it may have: never past the pane's end), then the list.
struct ProfRows {
    u32 lanes = 0;
    bool heap = false;
    u32 crumb = 0;
    u32 flame = 0, room = 0;
};
ProfRows prof_rows(u32 rows, u32 above, u32 lanes, bool heap);

}  // namespace blit

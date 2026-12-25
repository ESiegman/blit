#pragma once
// What a wave tab has on show, taken out of it: its rows over a stretch of
// time, as CSV (a line each time one of them changes) or as a drawing
// (diagram.hpp), which is saved as an SVG or a PNG. Knows no window:
// wavetabs.cpp gives it the rows, appwave.cpp asks where they go.
#include <memory>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "diagram.hpp"
#include "wavetile.hpp"
#include "waveview.hpp"

namespace blit {

struct WaveExportRow {
    std::string name;  // as the names column says it ("tb.count[7:0]"); a group's name
    std::string path;  // the same with its whole path, for a bit of a bus too ("tb.bus[3]")
    u32 lane = ~0u;    // (~0u: a group's heading)
    WaveFormat fmt;
    u8 colour = 0;  // given it (WaveLooks::colours)
    u8 depth = 0;
};

struct WaveExport {
    std::shared_ptr<const Wave> wave;
    std::shared_ptr<const WaveLooks> looks;
    std::vector<WaveExportRow> rows;
    u64 from = 0, to = 0;  // (both in it)
    std::vector<std::pair<u64, std::string>> marks;  // the cursor ("") and the markers ("a") in it
    size_t signals() const;  // (rows that are not headings)
};

// A line of names ("time (ps)", "tb.count[7:0] (hex)"), the values at
// `from`, then a line each time one changes: every value in it, written as
// its row is ("x" before its first; an event 1 at its times). False, and
// why, past `most` lines, or stopped.
bool wave_export_csv(const WaveExport& e, u64 most, std::stop_token stop, std::string* out, std::string* why);

// The rows as the tab draws them: the names, a ruler, bits as lines, buses
// as boxes with their values, plots as curves. A stretch with more changes
// than there is room for is a band. False: stopped.
bool wave_export_draw(const WaveExport& e, const DiagramStyle& style, Drawing* out);

}  // namespace blit

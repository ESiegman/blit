#pragma once
// A trace's view as it is kept for its file (keptviews.hpp): the window,
// the cursor and the line it is on, the tracks folded and hidden, and the
// lettered markers. The tracks are kept by their names and those of the
// groups they are in, so that what still fits comes back to a trace
// recorded again. JSON, with a version.
#include <string>
#include <string_view>
#include <vector>

#include "traceview.hpp"

namespace blit {

// Each track's name for this, by its number: its groups' names and its own,
// with a number after it where another before it has the same.
std::vector<std::string> trace_track_names(const TraceIndex& ix);

// (names: trace_track_names of the view's trace)
std::string trace_kept_json(const TraceView& v, const std::vector<std::string>& names);
// The view put as it was kept. What the trace has no more (a track, a
// marker past its end) is left out and counted in *lost. False, the view as
// it was: no such text, or a newer blit's.
bool trace_kept_parse(TraceView& v, const std::vector<std::string>& names, std::string_view text, u32* lost);

}  // namespace blit

#pragma once
// Two runs of a design compared (the wave tab's "keep this run to
// compare"): a signal of this run against the same signal of the kept one,
// the kept one's times moved by `offset` (this run's time is the kept one's
// plus offset: two traces lined up at a marker), its values written in a
// row's format and compared as written. Knows no window.
#include "timeline.hpp"
#include "waveview.hpp"

namespace blit {

// Whether the two differ anywhere: a change at another time, or another value.
bool wave_lanes_differ(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f);
// Whether their values differ at time t (one with a value and one without is a difference).
bool wave_differ_at(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 t);
// The next time after `from` (back: the last before it) where a stretch of
// difference starts: they differ there and did not just before; false if
// there is none.
bool wave_next_difference(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 from, bool back, u64* out);

}  // namespace blit

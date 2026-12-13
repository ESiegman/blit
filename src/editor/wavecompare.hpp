#pragma once
// Two runs of a design compared (the wave tab's "keep this run to
// compare"): a signal of this run against the same signal of the kept one,
// the kept one's times moved by `offset` (this run's time is the kept one's
// plus offset: two traces lined up at a marker), its values compared in a
// row's format (the bits it shows: one bit of a bus for a bit's row). Only
// where both runs are, [lo, hi] in this run's time: a run that stopped
// sooner (a failing one) is not different everywhere after its end. Knows
// no window.
#include "timeline.hpp"
#include "waveview.hpp"

namespace blit {

// The stretch both runs reach, in this run's time (each run's first and
// last time, the kept one's moved by offset); false if there is none.
bool wave_overlap(u64 a_start, u64 a_end, u64 b_start, u64 b_end, i64 offset, u64* lo, u64* hi);
// Whether the two differ anywhere in [lo, hi]: another value at some time
// (an event at a time the other has none). Each lane's changes are read
// once, in order.
bool wave_lanes_differ(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 lo, u64 hi);
// Whether their values differ at time t (one with a value and one without is a difference).
bool wave_differ_at(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 t);
// The next time after `from` (back: the last before it), in [lo, hi],
// where a stretch of difference starts: they differ there and did not just
// before; false if there is none.
bool wave_next_difference(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 from, bool back, u64 lo, u64 hi, u64* out);

}  // namespace blit

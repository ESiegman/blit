#pragma once
// The samples a trigger sequence (trigseq.hpp) is tried on, out of a dump
// already read (wave.hpp): an ILA's capture, a LiteScope capture, or a
// simulation, sampled at a clock's rising edges as an analyser in the
// design would. Another analyser's capture is another row of kKinds.
#include <string>
#include <vector>

#include "common.hpp"
#include "trigseq.hpp"

namespace blit {

struct Wave;

// The signals of a dump that can be compared, by their paths.
std::vector<TrigSignal> trig_signals(const Wave& w);

struct TrigTaken {
    TrigSamples samples;
    std::vector<u64> times;  // each sample's time in the dump
    std::string what;        // "samples of the ILA", "rising edges of tb.clk"
    std::vector<u64> triggers;  // the samples the capture itself triggered at (an analyser's)
};
// The signals `names` stand for, at each sample, called by those names. clock: a simulation's ("":
// the dump's own, if it has one clock by its name). False, and why, for a
// name that is no signal's, or no clock. Hold the wave's lock shared.
bool trig_take(const Wave& w, const std::vector<std::string>& names, const std::string& clock, TrigTaken* out, std::string* why);

}  // namespace blit

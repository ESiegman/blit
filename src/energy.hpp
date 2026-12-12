#pragma once
// Energy per region (the research notes' B2, after Quanto, Fonseca et al.,
// OSDI 2008): a PPK2 recording's current joined with its logic inputs.
// The firmware drives a GPIO high around a region of interest (a radio
// send, a sensor read) and the GPIO is wired to one of the PPK2's D0..D7;
// each input that went high is a region, and its energy is the current
// while it was high, times the board's voltage, over that time.
//
// The recording is appppk2.cpp's helper's VCD: `#T` times in µs, `rX a`
// the current in µA averaged over the samples since the time before (at
// the last of them), `0d`..`1k` the inputs D0..D7 as they change.
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct EnergyRegion {
    int channel = 0;     // D0..D7
    std::string name;    // as the board names it ("D3" where it doesn't)
    u32 passes = 0;      // times it went high and low again
    double high_us = 0;  // time spent high (passes' and one still under way)
    double uj = 0;       // energy while high
    double passes_uj = 0;  // of that, the passes' that ended (not one still under way)
    double longest_us = 0, shortest_us = 0;
};

struct EnergyReport {
    double mv = 0;           // the board's voltage (the recording's, else as given)
    bool mv_said = false;    // (the recording said it)
    double span_us = 0;      // from the first current to the last
    double uj = 0;           // all of it
    double outside_uj = 0, outside_us = 0;  // in no region
    std::vector<EnergyRegion> regions;  // (those that went high)
    std::string why;         // (not a recording: why)
};

// The recording's text (`mv`: the voltage where it doesn't say; names: D0..D7's).
EnergyReport energy_regions(std::string_view vcd, double mv, const std::array<std::string, 8>& names);
// As a Markdown report.
std::string energy_markdown(const EnergyReport& r, const std::string& what);

}  // namespace blit

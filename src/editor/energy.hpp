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
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct FeedMetric;  // (runfeed.hpp)

struct EnergyRegion {
    int channel = 0;     // D0..D7
    std::string name;    // as the board names it ("D3" where it doesn't)
    u32 passes = 0;      // times it went high and low again
    double high_us = 0;  // time spent high (passes' and one still under way)
    double uj = 0;       // energy while high
    double passes_uj = 0;  // of that, the passes' that ended (not one still under way)
    double error_uj = -1;  // the standard error of one's mean energy, from how the passes differ (-1: fewer than two)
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

// A recording read a piece at a time (one of hours is gigabytes): feed()
// takes the text as it comes, cut anywhere (false: it is not a recording,
// and no more is wanted), and report() says what it comes to. `mv`: the
// voltage where it doesn't say; names: D0..D7's.
class EnergyReader {
public:
    EnergyReader(double mv, std::array<std::string, 8> names);
    bool feed(std::string_view part);
    EnergyReport report();

private:
    void take(std::string_view line);
    static constexpr double kSampleUs = 10;  // (the PPK2 samples at 100 kHz)
    EnergyReport r_;
    std::array<std::string, 8> names_;
    std::string rest_;  // (a line's start, the rest of it not yet come)
    // The inputs' ids (the helper's: d..k), and the current's (a).
    std::array<std::string, 8> ids_;
    std::string current_;
    bool header_ = true;
    double t_ = 0, last_current_t_ = -kSampleUs;  // (the helper's first sample is at 0)
    std::array<int, 8> level_{};
    std::array<double, 8> rose_{};
    std::array<std::vector<std::pair<double, double>>, 8> closed_;  // (high spans ended since the bin before)
    std::array<u32, 8> passes_{};
    std::array<double, 8> longest_{}, shortest_{};
    // Energy of the passes that ended, and of the one under way so far: a
    // pass the recording stops in is not one of each's (mean) passes.
    std::array<double, 8> passes_uj_{}, open_uj_{};
    std::array<double, 8> squares_{};  // (each ended pass's energy, squared)
};

// A recording's samples as CSV, read a piece at a time as EnergyReader does:
// the seconds from the first, the current (and its lowest and highest) in
// microamps, then the inputs as they were then, 0 or 1, each named as the
// board names it. An input that changes between two samples has a line of
// its own, its currents empty (as a plot's CSV has a line's missing ones).
class EnergyCsv {
public:
    explicit EnergyCsv(std::array<std::string, 8> names) : names_(std::move(names)) {}
    bool feed(std::string_view part, std::string* out);  // (its lines added to out; false: not a recording)
    void end(std::string* out) { row(out); }             // the last time's line
    u64 samples() const { return samples_; }             // lines with a current

private:
    void take(std::string_view line, std::string* out);
    void row(std::string* out);
    std::array<std::string, 8> names_;
    std::array<std::string, 11> ids_;     // current_uA, lowest_uA, highest_uA, D0 to D7
    std::array<std::string, 11> values_;  // (an input's stays until it changes)
    std::string rest_, time_;
    bool header_ = true, bad_ = false, any_ = false;
    u64 samples_ = 0;
};

// The recording's text, whole (`mv`: the voltage where it doesn't say; names: D0..D7's).
EnergyReport energy_regions(std::string_view vcd, double mv, const std::array<std::string, 8>& names);
// As a Markdown report.
std::string energy_markdown(const EnergyReport& r, const std::string& what);
// As numbers kept at a commit, none of which depends on how long it was
// recorded: each region's joules a pass ("energy a pass: radio send" "J"),
// or the mean power of a recording with no region ("power: the board" "W").
std::vector<FeedMetric> energy_metrics(const EnergyReport& r);

}  // namespace blit

#pragma once
// Whether a number measured at two commits has changed: the one rule behind
// every comparison by commit ("What changed", the benchmarks' pages, compile
// times, an FPGA's trend), so that they all give the same verdict. Two runs
// of something that did not change never take exactly as long: where both
// measurements say how much their runs vary, the change has to be more than
// that; where one does not, it has to reach a limit for its kind of number
// (number_rule). Knows neither where numbers are kept (runfeed.hpp) nor how
// they are shown.
//
// A new kind of number kept by commit needs a row in numberchange.cpp's
// kRules, if the others are not right for it; what compares two asks
//   number_change(before, now, number_rule(name, unit)).verdict
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A number, and what is known of how far it may be off.
struct Measured {
    double value = 0;                   // (not finite: not known)
    double error = -1;                  // its standard error, in its own unit (-1: not known)
    std::vector<double> samples = {};   // each run's, where there are several
};

enum class BetterWay : u8 { kNeither, kLess, kMore };  // which is better

// What counts as a change of a kind of number with no spread known. All 0:
// any difference does.
struct NumberRule {
    BetterWay better = BetterWay::kNeither;
    double part = 0;    // this part of the number (of the better of the two), and
    double least = 0;   // this much, in its unit
    double one = 0;     // and this much, where the better of the two is as much itself (a resource is counted in ones, but a block RAM has halves)
    bool band = false;  // a change is what is beyond `part` of the number before, rather than what reaches it
    bool zero = false;  // going below 0, or no longer, is a change whatever its size (a slack: timing met or not), a known spread or not
};
// The rule for a number by the name and unit it is kept under ("bench:
// fft" "ms", "synth: WNS" "ns", "size: FLASH" "B").
NumberRule number_rule(std::string_view name, std::string_view unit);

enum class NumberVerdict : u8 {
    kSame,     // no more than the noise
    kBetter,
    kWorse,
    kChanged,  // it did, and neither way is the better one
    kUnknown,  // one of the two is not known
};
struct NumberChange {
    NumberVerdict verdict = NumberVerdict::kSame;
    // What told, for the views that say so (-1: not that):
    double p = -1;     // the U test's, of both sides' runs
    double band = -1;  // the part of the number before that the change had to be beyond (with p: or reach)
};
// `together`: the two were timed in turn, so that a slower machine slowed both.
NumberChange number_change(const Measured& before, const Measured& now, const NumberRule& rule, bool together = false);
inline bool number_changed(NumberVerdict v) { return v == NumberVerdict::kBetter || v == NumberVerdict::kWorse || v == NumberVerdict::kChanged; }

// The runs a side needs for the U test to say anything.
inline constexpr size_t kEnoughRuns = 5;
// Runs as they are kept with a number: all of them, or where there are more
// than 1,000 that many, spread evenly over them by size. number_change looks
// at no more than these either, so that what is kept gives the same verdict.
std::vector<double> samples_kept(std::vector<double> samples);

// ---------------------------------------------------------------- the parts

double median_of(std::vector<double> v);  // (0 of none)
// The robust standard deviation, as a part of the median: the median distance
// from it, 1.4826 of which is a normal spread's. A few far runs do not move it.
double usual_spread(const std::vector<double>& samples);
// The standard error of their mean (-1: fewer than two).
double standard_error(const std::vector<double>& samples);
// The Mann-Whitney U test's two-sided p for two samples (normal approximation, ties corrected).
double mann_whitney_p(const std::vector<double>& a, const std::vector<double>& b);

}  // namespace blit

// Causal profiles (Coz, Curtsinger and Berger, SOSP 2015): a profile.coz
// (or profile.jsonl) read as Coz's own viewer reads it, each line's
// speedup curve worked out for each progress point (how much faster the
// program goes, if that line were made so much faster), the lines ranked
// by impact (the curve's largest normalized area, as the viewer sorts
// them), and written as a report. Pure: the app runs coz and shows it.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CozMeasure {
    double speedup = 0;   // how much faster the line was made, 0..1
    double progress = 0;  // how much faster the progress point went (negative: slower)
};

struct CozCurve {
    std::string point;     // the progress point (its name, or file:line)
    bool latency = false;  // a latency point (shorter is better), not a throughput one
    std::vector<CozMeasure> m;  // by speedup, 0 first
};

struct CozLine {
    std::string where;  // file:line, as the program's debug information has it
    double impact = 0;  // the largest normalized area under its curves
    double best = 0, worst = 0;  // its curves' highest and lowest progress
    u64 samples = 0;    // the samples that landed on it
    std::vector<CozCurve> curves;
};

struct CozProfile {
    std::vector<CozLine> lines;  // by impact, the largest first
    std::vector<std::string> points;  // the progress points seen
    size_t experiments = 0;      // the experiments read (those on coz.h itself left out)
    int min_points = 0;          // the fewest measurements a curve needed to be kept
    double runtime_s = 0;        // the program's run, when the profile says
    std::string error;           // why nothing could be read
};

// A profile read: Coz's tab-separated lines (profile.coz) or its JSON lines
// (profile.jsonl), from one run or several appended. A curve needs
// min_points measurements; as the viewer's slider does, it asks for fewer
// (down to none) until some line has a curve.
CozProfile coz_read(std::string_view text, int min_points = 10);

// The profile as a Markdown report: the lines by impact, each linked to
// its place (a relative path taken from dir), and each one's curve.
std::string coz_report(const CozProfile& p, const std::string& title, const std::string& dir);

}  // namespace blit

#pragma once
// A program on its CPU's roofline: what the machine can do (its ceilings,
// measured: floating-point peaks, and how fast each cache and the memory are
// read) and what the program did (its floating-point operations, and the
// bytes that came through each level), so that the chart says which ceiling
// it is under and how far.
//
// Three steps, each a shell script run on the machine and its words read: what
// can be counted there (roof_probe), the program counted (roof_count), the
// ceilings (roof_bench). Which events count what is a table (RoofSource): a
// CPU of another make is another row. What perf cannot count, LIKWID's groups
// may, where it is installed. Pure: text in, data out.
#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "chart.hpp"
#include "common.hpp"

namespace blit {

// What is counted. (Bytes: what came from that level or from beyond it.)
enum class RoofCount : u8 { kDouble, kSingle, kFlops, kL2, kL3, kDram };
inline constexpr size_t kRoofCounts = 6;
const char* roof_count_words(RoofCount c);  // "bytes from memory"

// An event that counts it, and what one of it stands for: so many of one
// thing. (One that perf gives in bytes, "MiB", is that many.)
struct RoofEvent {
    enum Unit : u8 { kOne, kLine, kVector };  // (a cache line's bytes; 128 bits' worth of a vector whose length is the machine's)
    const char* name;
    double times = 1;
    Unit unit = kOne;
};
struct RoofSource {
    RoofCount what;
    std::vector<RoofEvent> events;
    const char* note;  // what it leaves out ("": nothing)
};
const std::vector<RoofSource>& roof_sources();  // in the order they are asked

struct RoofProbe {
    u32 line = 64, vector_bits = 0;
    std::vector<std::string> events;  // of the sources', those perf counts there
    std::string why;                  // its words, where it counts nothing at all
    std::vector<std::string> groups;  // LIKWID's
    bool perf = false, likwid = false, compiler = false;
};
std::string roof_probe_script();
RoofProbe roof_probe(std::string_view text);

// What will be counted, and by what.
struct RoofPlan {
    RoofProbe probe;
    std::vector<size_t> sources;       // of roof_sources()
    std::vector<std::string> groups;   // LIKWID's, a run each
};
RoofPlan roof_plan(RoofProbe probe);
// `program` a shell word, `args` shell words.
std::string roof_count_script(const RoofPlan& plan, const std::string& program, const std::string& args);

struct RoofMeasure {
    std::array<double, kRoofCounts> count;        // NaN: not counted
    std::array<std::string, kRoofCounts> by, note;  // what counted it, what that leaves out
    double seconds = 0, cpu_seconds = 0;
    int status = 0;
    std::string error;  // perf's own words, when it ran nothing
    std::vector<std::string> missing;  // events known there that counted nothing
    RoofMeasure();
    bool has(RoofCount c) const;
    double flops() const;               // all of them (NaN: not known)
    double rate() const;                // a second
    double intensity(RoofCount from) const;  // operations a byte from there
    u32 threads() const;                // as many CPUs as it kept busy, 1 at least
};
RoofMeasure roof_measure(const RoofPlan& plan, std::string_view text);

struct RoofCeilings {
    u32 cores = 0, threads = 0;
    std::map<std::string, double> peak;  // "dp vector": operations a second
    std::map<std::string, double> read;  // "L1", "DRAM": bytes a second
    std::map<std::string, double> size;  // "L1": bytes
    std::string error;
    bool empty() const { return peak.empty() && read.empty(); }
};
std::string_view roof_bench_source();  // (cpuroofbench.cpp)
std::string roof_bench_script(u32 threads);
RoofCeilings roof_ceilings(std::string_view text);

// The program's place under them: what bounds it at a level's intensity, and
// the share of that it reached.
struct RoofPoint {
    RoofCount from = RoofCount::kDram;
    double intensity = 0, rate = 0, bound = 0;
    bool by_level = false;  // (bounded by that level's bandwidth, else by the peak)
};
std::vector<RoofPoint> roof_points(const RoofCeilings& c, const RoofMeasure& m);

bool roof_chart(const RoofCeilings& c, const RoofMeasure& m, const std::string& name, Chart* out);  // (false: neither ceilings nor a point)
std::string roof_said(const RoofCeilings& c, const RoofMeasure& m);  // in a line
std::string roof_markdown(const RoofPlan& plan, const RoofCeilings& c, const RoofMeasure& m, const std::string& name);

}  // namespace blit

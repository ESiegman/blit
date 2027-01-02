#pragma once
// CPU energy (RAPL): a program run a few times under `perf stat -a` with
// the power PMU's energy counters (energy-pkg, -cores, -ram, -gpu, -psys:
// whichever this CPU has), then the machine left idle for as long, so that
// what the program drew can be told from what the machine draws anyway; a
// page of joules per run, their spread, the mean power, and the change from
// the last measurement. Linux's (a Mac's counters are powermetrics', as
// root).
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct FeedMetric;  // (runfeed.hpp)

struct RaplCount {
    std::string event;  // "power/energy-pkg/"
    double value = 0;   // per run (perf's mean over -r runs)
    std::string unit;   // "Joules"
    double spread = 0;  // perf's +- %, over the runs
};
struct RaplRun {
    std::vector<RaplCount> energy;
    double seconds = 0, seconds_spread = 0;  // each run's (duration_time)
    int unsupported = 0;  // energy events perf could not count ("<not supported>": as a user, not allowed)
    bool empty() const { return energy.empty(); }
};
// perf stat -j's lines.
RaplRun rapl_perf_json(std::string_view text);

struct RaplMeasure {
    RaplRun run, idle;
    int status = 0;
    std::string error;  // the first lines of stderr: perf's own when it ran nothing, else the program's
    bool no_counters = false;  // no power PMU: no RAPL here
};
// What the script prints: "blit: ..." lines, perf's JSON between.
RaplMeasure rapl_output(std::string_view text);
// The shell: the program (a shell word) and its arguments (shell words), run repeats times.
std::string rapl_script(const std::string& program, const std::string& args, int repeats);
// Why perf counted nothing, and what to do about it.
std::string rapl_why(const RaplMeasure& m);
// before: the last measurement's run (empty: none).
std::string rapl_markdown(const RaplMeasure& m, const std::string& name, const RaplRun& before, int repeats);

// A run's joules as numbers kept at a commit, a domain each ("energy: fft
// (pkg)" 12.5 "J", with perf's spread): what the machine drew, idle and all,
// as the page's "Per run". None of a program that failed, nor of a counter
// that read 0 (a virtual machine's).
std::vector<FeedMetric> rapl_metrics(const RaplMeasure& m, const std::string& name);

}  // namespace blit

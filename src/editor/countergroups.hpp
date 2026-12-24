#pragma once
// Hardware counters by the group: what a CPU's own tools count together for
// one question (LIKWID's performance groups, perf's metric groups), a
// program run under one of them, and a page of what came of it, with what
// this CPU, or this machine, does not count said by name.
//
// A tool is a row of counter_tools(): how its groups are listed, how a
// program is run under one, and its words read. Which groups there are is
// the tool's to say, for whatever CPU it runs on. Pure: text in, data out
// (appcounters.cpp runs them).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CounterGroup {
    std::string name, about;  // "MEM_DP", "Overview of arithmetic and main memory performance"
    size_t tool = 0;          // which of counter_tools()
};

struct CounterValue {
    std::string name, unit;    // "Memory bandwidth", "MBytes/s"
    std::vector<double> each;  // by CPU (NaN: not counted there), or the one number
    double running = 100;      // the share of the run it was counted for (they take turns), %
    double total() const;      // of those counted (NaN: none was)
    double mean() const;
    double least() const;
    double most() const;
    bool adds() const;  // several CPUs' make a total: a rate, a volume, an energy, a count (not a ratio, a clock)
};

struct CounterReading {
    std::string group, cpu;          // (cpu: its name, where the tool says)
    std::vector<std::string> cpus;   // the CPUs of `each` ("HWThread 0"); none: one number for the program
    std::vector<CounterValue> metrics, events;
    std::vector<std::string> missing;  // events the CPU or the machine did not count
    double seconds = 0;              // the run's (0: not said)
    std::string error;               // why nothing was counted ("": something was)
    const CounterValue* metric(std::string_view name, std::string_view unit) const;
};

struct CounterTool {
    const char* name;     // "LIKWID"
    const char* program;  // what is run
    const char* list;     // a shell's words that print its groups
    std::vector<CounterGroup> (*groups)(std::string_view text);
    // The shell's words that run a program (a shell word), with its arguments
    // (shell words), under a group, and print what it counted, then "blit: err"
    // lines of what it said itself.
    std::string (*run)(const std::string& group, const std::string& program, const std::string& args);
    CounterReading (*read)(std::string_view text);
};
const std::vector<CounterTool>& counter_tools();

// Every tool's groups asked for at once, and read; `none`: the tools that are
// not installed there.
std::string counter_list_script();
std::vector<CounterGroup> counter_list(std::string_view text, std::vector<std::string>* none);

// The page: the metrics (each CPU's together), those of each CPU where there
// are a few, the events, and what is missing.
std::string counter_markdown(const CounterReading& r, const CounterTool& tool, const std::string& program);

// "12.3 G" for 12.3e9: a count or a rate in three figures.
std::string counter_amount(double v);

// perf stat -j's lines, whatever was counted (cpuroof.cpp reads them too).
CounterReading perf_stat_read(std::string_view text);

}  // namespace blit

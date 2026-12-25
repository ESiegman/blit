#pragma once
// System calls on a timeline (G7): strace's output (Linux; -f -ttt -T, the
// times since the epoch, or -tt's times of day) and fs_usage's (a Mac's, -w)
// read into a TraceIndex: a track for each thread, under its process (strace
// tells a thread from a process by clone's CLONE_THREAD, and names a
// process by the programs it ran, "sh → sleep"; fs_usage names it, its
// threads by number), each call a span named by the call, and by its error
// where it failed ("openat ENOENT"), its line its detail; signals and exits
// instants. Their times are
// the wall clock's, so a trace tab of them joins the time bus with its clock
// known (TraceAbout::wall_clock). And bpftrace's JSON lines (-f json) as
// named numbers and printf's lines, for a plot (StreamPlot) that joins the
// bus too. Pure: tracerocpd.cpp's read_trace_file and appsystrace.cpp's runs
// use them.
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tracereaders.hpp"

namespace blit {

// For times of day (strace -tt, fs_usage): when the output was written (its
// file's mtime, Unix ns: each time is the last of that time of day at or
// before it, a minute's leeway) and the local zone's offset from UTC then.
struct SysClock {
    i64 ref_ns = 0;
    i32 utc_offset_s = 0;
};

// A time of day (ns from midnight, local) as Unix ns by the clock.
i64 sys_time_of_day(i64 tod_ns, const SysClock& clock);

// Whether a file's first lines are strace's (with times), or fs_usage's.
bool looks_like_strace(std::string_view head);
bool looks_like_fs_usage(std::string_view head);
bool read_strace(std::string_view text, const SysClock& clock, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});
bool read_fs_usage(std::string_view text, const SysClock& clock, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});

// The command lines that record them to `file`, for a terminal (sh's
// words; `command` sh's text already). strace runs `command` under sh,
// following its children, each call's start since the epoch and its length,
// file descriptors' paths (`sudo`: as root, where the kernel lets no one
// else attach to a process that is not one's child). fs_usage runs as root
// (sudo asks its password in the terminal first) and watches by name: it
// starts, then `command`, and is stopped a moment after the command ends,
// or when Ctrl+C, a hang-up or a TERM ends it.
// Attached to a process by its number, each goes on until Ctrl+C.
std::string strace_command(const std::string& file, const std::string& command);
std::string strace_attach_command(const std::string& file, i64 pid, bool sudo);
std::string fs_usage_command(const std::string& file, const std::string& command);
std::string fs_usage_attach_command(const std::string& file, i64 pid);
// The name fs_usage watches a command's program by: the last part of its
// path, past settings, the programs that run another, and what sh does
// itself ("./build/app --x" is "app"; "cd build && sudo A=/tmp python3 x.py"
// is "python3"; "": no program).
std::string fs_usage_name(std::string_view command);

// One line of bpftrace's JSON output (-f json): the numbers it has, named
// for a plot (a map printed, @x = 3 as "x", @x[bash] = 3 as "x_bash"; a
// stats map's value; print's value as "value"), printf's text as its lines
// (StreamPlot::line finds numbers in them), and what it says about itself
// (probes attached, events lost, an error; a histogram, which is not
// plotted), "" for nothing. False when it is not one of its lines.
struct BpfLine {
    std::vector<std::pair<std::string, double>> values;
    std::vector<std::string> text;
    std::string said;
    bool error = false;  // (said is an error's)
};
bool bpftrace_line(std::string_view line, BpfLine* out);
// The command line that runs a bpftrace program (a file's path, or the
// program's text) with its JSON to `file`.
std::string bpftrace_command(const std::string& file, const std::string& program, bool is_file);

}  // namespace blit

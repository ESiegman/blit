#pragma once
// Profiles made elsewhere, read into blit's (profile.hpp), so that the
// Profile tab's flame graph, bottom-up, callers and callees, timeline and
// Compare work on them as on its own recordings ("Open a profile…"):
//
// - a rocpd database (rocprofv3's, rocprof-sys's): the GPU's time, each
//   kernel dispatch a sample weighing its duration, on a lane for its
//   queue, and each memory copy on a lane of copies; asked here, or there
//   by blit's agent (kQuery);
// - speedscope's JSON (sampled and evented profiles, each a thread);
// - collapsed stacks, "outer;inner;leaf 12" a line (Brendan Gregg's
//   folded format: perf's stackcollapse, py-spy, heaptrack_print -F);
// - rocprofv3's PC samples (CSV), each where a kernel was, by source line;
// - blit's own kept profiles, and perf script's text;
// - Python's: cProfile's (pstats, `python -m cProfile -o run.prof`) and
//   line_profiler's `.lprof`, read by a small helper run with the python3
//   where the file is (pstats and pickle are Python's own; never a Python
//   or a module found beside the file, which may be anyone's); and
//   Scalene's JSON, read here; and what `python -X importtime` prints
//   (importtime.hpp).
// - perf's perf.data and Instruments' .trace, read by the profiler that
//   made them (profile.hpp's read_recording).
// - a build's times: Clang's -ftime-trace and ninja's .ninja_log;
// - Tracy's captures (.tracy, through tracy-csvexport) and its CSV;
// - Valgrind's: massif's heap (where the most of it was allocated, as a
//   tree; the heap over time, for the memory lane) and callgrind's call
//   graph (its first event, Ir mostly, shared out down the calls as stacks);
// - Proton's, Triton's profiler (proton.hpp).
#include <stop_token>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct Profile;
class SqlDb;

// A Python function's file in a library (site-packages, the standard
// library) or Python's own (a built-in, a frozen module): not the
// program's.
inline bool python_library(std::string_view file) {
    return file.empty() || file.front() == '<' || file.find("/site-packages/") != std::string_view::npos || file.find("/dist-packages/") != std::string_view::npos ||
           file.find("/lib/python3") != std::string_view::npos || file.find("/lib/pypy") != std::string_view::npos;
}

// A file read as whichever of those it is (here, or another machine's).
bool read_profile_file(const std::string& path, std::stop_token stop, Profile* out, std::string* why);

// (Each of these, asked to stop, returns false within a line or a sample of
// what it reads, `why` "Stopped".)
bool read_rocpd(SqlDb& db, std::stop_token stop, Profile* out, std::string* why);
bool parse_speedscope(std::string text, Profile* out, std::string* why, std::stop_token stop = {});
bool parse_collapsed(std::string_view text, Profile* out, std::string* why, std::stop_token stop = {});
// What the Python helper wrote of a cProfile or line_profiler file
// (pyprof_helper()): frames and stacks, each line a stack of its own for
// line_profiler, with how often it ran.
bool parse_pyprof(std::string_view text, Profile* out, std::string* why, std::stop_token stop = {});
// MATLAB's profiler's (profile('info'), as blit's blit_profile.m writes it:
// each function's total time, its children's with their times, its
// callers and its lines' times and counts): its call tree made from them,
// each function's time shared out among its callers as each call took (as
// cProfile's is), and each line's time.
bool parse_matlab_profile(std::string_view text, Profile* out, std::string* why, std::stop_token stop = {});
// Scalene's JSON (`scalene run`'s scalene-profile.json, `--json`): its
// stacks with their Python and native time, else each line's share.
bool parse_scalene(std::string text, Profile* out, std::string* why, std::stop_token stop = {});
// The helper's text (for the tests: run by hand on a file).
const char* pyprof_helper();
// A build's times: Clang's -ftime-trace of a file's compile (a Chrome trace:
// its spans nested as stacks, each its own time; name, given, the frame
// outside them all and the thread's name), and ninja's .ninja_log (each
// step on a lane of the jobs that ran at once, under its kind). (from, to:
// the trace's first and last moments, in seconds since the epoch, put with
// those already there; none: the profile's seconds are its own.)
bool parse_time_trace(std::string_view text, std::string_view name, u64 thread, Profile* out, std::string* why, double* from, double* to);
bool parse_ninja_log(std::string_view text, Profile* out, std::string* why);
// Tracy's zones, as tracy-csvexport -u writes them (each zone run: its
// name, place, start and length in ns, thread): nested as stacks on a lane
// for each thread. (A .tracy capture is read through tracy-csvexport.)
bool parse_tracy_csv(std::string_view text, Profile* out, std::string* why, std::stop_token stop = {});
bool parse_massif(std::string_view text, Profile* out, std::string* why, std::stop_token stop = {});
bool parse_callgrind(std::string_view text, Profile* out, std::string* why, std::stop_token stop = {});
// rocprofv3's PC samples (its pc_sampling_stochastic.csv or _host_trap.csv),
// each a sample of the kernel it was in, at its source line, on a lane for
// its GPU; the kernels' names from its kernel_trace.csv where the samples
// have none.
bool parse_pc_samples(std::string samples, std::string kernels, Profile* out, std::string* why, std::stop_token stop = {});
// rocprofv3's thread trace's stats (--att: stats_ui_output_agent_N_dispatch_M.csv):
// each instruction's cycles (its Latency) at its source line, for the ISA
// tab as PC samples are, with the cycles it stalled and sat idle.
bool parse_thread_trace_stats(std::string csv, Profile* out, std::string* why, std::stop_token stop = {});

}  // namespace blit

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
// - blit's own kept profiles, and perf script's text.
#include <stop_token>
#include <string>
#include <string_view>

namespace blit {

struct Profile;
class SqlDb;

// A file read as whichever of those it is (here, or another machine's).
bool read_profile_file(const std::string& path, std::stop_token stop, Profile* out, std::string* why);

bool read_rocpd(SqlDb& db, std::stop_token stop, Profile* out, std::string* why);
bool parse_speedscope(std::string text, Profile* out, std::string* why);
bool parse_collapsed(std::string_view text, Profile* out, std::string* why);
// rocprofv3's PC samples (its pc_sampling_stochastic.csv or _host_trap.csv),
// each a sample of the kernel it was in, at its source line, on a lane for
// its GPU; the kernels' names from its kernel_trace.csv where the samples
// have none.
bool parse_pc_samples(std::string samples, std::string kernels, Profile* out, std::string* why);
// rocprofv3's thread trace's stats (--att: stats_ui_output_agent_N_dispatch_M.csv):
// each instruction's cycles (its Latency) at its source line, for the ISA
// tab as PC samples are, with the cycles it stalled and sat idle.
bool parse_thread_trace_stats(std::string csv, Profile* out, std::string* why);

}  // namespace blit

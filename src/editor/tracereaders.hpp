#pragma once
// Readers into a TraceIndex (traceindex.hpp): Chrome's trace JSON (its
// traceEvents: B/E, X, i, C, s/f flows, M names; as clang's -ftime-trace,
// PyTorch's profiler and Perfetto's export write it), and rocprofv3's rocpd
// database (its regions, kernels, memory copies and markers; read where it
// is, through blit's agent for one on another machine); Perfetto's, OTF2
// archives and Nsight Systems' exports too.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gpuuse.hpp"
#include "traceindex.hpp"

namespace blit {

class SqlDb;
struct GpuTraffic;

struct TraceAbout {
    std::string program, host, gpu, kind;  // kind: "Chrome JSON", "rocpd 3.0.4", ...
    u64 api = 0, dispatches = 0, copies = 0, markers = 0;
    u64 spans = 0;    // (a trace of no API: its spans, all told)
    u64 samples = 0;  // (the CPU's, rocprof-sys's)
    u64 skipped = 0;  // events of kinds blit does not show (an async span never ended, an object's snapshot): said
    u64 messages = 0, collectives = 0;  // (between ranks)
    u32 ranks = 0;            // MPI's
    u32 clocks = 0;           // the tracks whose times were moved onto one clock (0: none needed to be)
    std::string broken;       // what of it was damaged or not there: said
    std::shared_ptr<GpuUse> use = std::make_shared<GpuUse>();  // (the GPU memory allocated and freed, the copies: gpuuse.hpp)
    std::string said;    // (what of the recording is not shown, in words, for the heading)
    std::string no_source;  // (why a span has no source place, in words)
    std::string waits;   // (where a GPU's waves waited, as Markdown: an AMD RGP profile's)
    std::string unit;    // (what its times count, where that is no ns: "instructions")
    std::shared_ptr<GpuTraffic> traffic;  // (what the GPUs sent each other: gpulinks.hpp; null: nothing)
    // How a reader asks for a machine's links between its GPUs, where the
    // trace has none (its tools' text, and where it is from); read_trace_file's.
    std::function<std::string(const std::string& host, std::string* from)> links_of;
    bool wall_clock = false;  // (its times were the wall clock's, Unix ns: the index's start() is when its time 0 was; strace's, fs_usage's)
};

bool read_chrome_trace(std::string_view text, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});
bool read_chrome_trace(std::string&& text, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});  // (the text taken, parsed where it is: not copied)
// (`most`: the rows asked for at most, of each of its views; more: said in
// TraceAbout::said.)
bool read_rocpd_trace(SqlDb& db, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why, u64 most = 8'000'000);
// What is said of a span that a trace begins and never ends, drawn to the trace's end.
inline constexpr const char* kNeverEnded = "never ended";
// Whether a file is a Chrome trace ("traceEvents", which may come after any
// length of metadata, or an array of objects with "ph").
bool looks_like_chrome_trace(std::string_view text);
// A Perfetto trace (its protobuf: rocprofv3's --output-format pftrace,
// rocprof-sys's, the Perfetto SDK's), deflated packets and all.
bool read_perfetto_trace(std::string_view bytes, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});
bool looks_like_perfetto(std::string_view head);
// rocprofv3's CSV output (tracecsv.cpp): its files (path, text), of one
// process or of several (each one's PID_ prefix, or folder).
bool looks_like_rocprof_csv(const std::string& path);
bool read_rocprof_csv(const std::vector<std::pair<std::string, std::string>>& files, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});
// An OTF2 archive (Score-P's: traceotf2.cpp): its anchor's bytes (NAME.otf2),
// its other files read by their names beside it (`stem`, NAME: "NAME.def",
// "NAME/3.evt"), each location's as its turn comes.
using TraceFileReader = std::function<bool(const std::string& name, std::string* bytes, std::string* why)>;
bool looks_like_otf2(std::string_view head);
bool read_otf2_trace(std::string_view anchor, const std::string& stem, const TraceFileReader& read, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why);
// NVIDIA Nsight Systems' report as nsys exports it to SQLite (tracensys.cpp):
// several, of one run's ranks (each a name for what is said of it), on one
// clock by when each one's session began.
struct NsysSession {
    u64 start = 0;   // when it began, Unix ns (0: not in it)
    u64 length = 0;  // (ns; 0: not in it)
};
bool looks_like_nsys(SqlDb& db, std::stop_token stop);
NsysSession nsys_session(SqlDb& db, std::stop_token stop);
bool read_nsys_trace(const std::vector<std::pair<std::string, SqlDb*>>& files, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why);
// A file read as whichever of those it is (here, or another machine's:
// a database asked there through blit's agent). progress: how much of it is
// read, 0 to 1, told now and then of one that takes a while. (tracerocpd.cpp,
// blit's own.)
bool read_trace_file(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why, const std::function<void(double)>& progress = {});
// A file that only the Trace tab opens, by its name: .otf2, .nsys-rep,
// .qdrep, SystemView's .SVDat, AMD's .rgp.
bool is_trace_path(std::string_view path);
// The database a trace is in (a file here, or asked where it is through
// blit's agent). A worker's call.
std::unique_ptr<SqlDb> open_trace_db(const std::string& path, std::stop_token stop, std::string* why);

}  // namespace blit

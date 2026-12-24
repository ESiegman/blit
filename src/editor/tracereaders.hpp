#pragma once
// Readers into a TraceIndex (traceindex.hpp): Chrome's trace JSON (its
// traceEvents: B/E, X, i, C, s/f flows, M names; as clang's -ftime-trace,
// PyTorch's profiler and Perfetto's export write it), and rocprofv3's rocpd
// database (its regions, kernels, memory copies and markers; read where it
// is, through blit's agent for one on another machine).
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "traceindex.hpp"

namespace blit {

class SqlDb;

struct TraceAbout {
    std::string program, host, gpu, kind;  // kind: "Chrome JSON", "rocpd 3.0.4", ...
    u64 api = 0, dispatches = 0, copies = 0, markers = 0;
    u64 spans = 0;    // (a trace of no API: its spans, all told)
    u64 samples = 0;  // (the CPU's, rocprof-sys's)
    u64 skipped = 0;  // events of kinds blit does not show (an async span never ended, an object's snapshot): said
    std::string memory;  // (GPU memory's peaks and what was never freed, as Markdown: rocprofv3's memory allocation trace)
    std::string said;    // (what of the recording is not shown, in words, for the heading)
    std::string no_source;  // (why a span has no source place, in words)
    std::string unit;    // (what its times count, where that is no ns: "instructions")
    bool wall_clock = false;  // (its times were the wall clock's, Unix ns: the index's start() is when its time 0 was; strace's, fs_usage's)
};

bool read_chrome_trace(std::string_view text, TraceIndex* out, TraceAbout* about, std::string* why);
bool read_chrome_trace(std::string&& text, TraceIndex* out, TraceAbout* about, std::string* why);  // (the text taken, parsed where it is: not copied)
bool read_rocpd_trace(SqlDb& db, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why);
// Whether a file's first bytes are a Chrome trace's ("traceEvents", or an
// array of objects with "ph").
bool looks_like_chrome_trace(std::string_view head);
// A Perfetto trace (its protobuf: rocprofv3's --output-format pftrace,
// rocprof-sys's, the Perfetto SDK's), deflated packets and all.
bool read_perfetto_trace(std::string_view bytes, TraceIndex* out, TraceAbout* about, std::string* why);
bool looks_like_perfetto(std::string_view head);
// rocprofv3's CSV output (tracecsv.cpp): its files (path, text), of one
// process or of several (each one's PID_ prefix, or folder).
bool looks_like_rocprof_csv(const std::string& path);
bool read_rocprof_csv(const std::vector<std::pair<std::string, std::string>>& files, TraceIndex* out, TraceAbout* about, std::string* why);
// A file read as whichever of those it is (here, or another machine's:
// a database asked there through blit's agent). progress: how much of it is
// read, 0 to 1, told now and then of one that takes a while. (tracerocpd.cpp,
// blit's own.)
bool read_trace_file(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why, const std::function<void(double)>& progress = {});

}  // namespace blit

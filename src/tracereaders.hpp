#pragma once
// Readers into a TraceIndex (traceindex.hpp): Chrome's trace JSON (its
// traceEvents: B/E, X, i, C, s/f flows, M names; as clang's -ftime-trace,
// PyTorch's profiler and Perfetto's export write it), and rocprofv3's rocpd
// database (its regions, kernels, memory copies and markers; read where it
// is, through blit's agent for one on another machine).
#include <stop_token>
#include <string>
#include <string_view>

#include "traceindex.hpp"

namespace blit {

class SqlDb;

struct TraceAbout {
    std::string program, host, gpu, kind;  // kind: "Chrome JSON", "rocpd 3.0.4", ...
    u64 api = 0, dispatches = 0, copies = 0, markers = 0;
    u64 spans = 0;    // (a trace of no API: its spans, all told)
    u64 samples = 0;  // (the CPU's, rocprof-sys's)
};

bool read_chrome_trace(std::string_view text, TraceIndex* out, TraceAbout* about, std::string* why);
bool read_rocpd_trace(SqlDb& db, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why);
// Whether a file's first bytes are a Chrome trace's ("traceEvents", or an
// array of objects with "ph").
bool looks_like_chrome_trace(std::string_view head);
// A Perfetto trace (its protobuf: rocprofv3's --output-format pftrace,
// rocprof-sys's, the Perfetto SDK's), deflated packets and all.
bool read_perfetto_trace(std::string_view bytes, TraceIndex* out, TraceAbout* about, std::string* why);
bool looks_like_perfetto(std::string_view head);
// A file read as whichever of those it is (here, or another machine's:
// a database asked there through blit's agent). (tracerocpd.cpp, blit's own.)
bool read_trace_file(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why);

}  // namespace blit

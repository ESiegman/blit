#pragma once
// Traces of every call a program made on the CPU, as the Trace tab shows
// them (traceindex.hpp): a uftrace recording (a folder, uftrace.data:
// traceuftrace.cpp) and a Fuchsia trace (tracefxt.cpp), the format
// magic-trace writes. Each is a reader of bytes into a TraceIndex, and says
// nothing of where they came from; a third one is a reader more. A function
// is linked to its source by what the recording says of it, else by the
// program's own debug information (FunctionSources).
//
// They are made for recordings of gigabytes: read once, from the file as it
// is (mapped, not copied), each span added in the order the index wants it.
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "tracereaders.hpp"

namespace blit {

// Where a function's source is, "file:line" ("": not known).
class FunctionSources {
public:
    virtual ~FunctionSources() = default;
    // Of a program or library by its path, the function whose symbol is
    // `symbol`, `addr` from where the module is loaded. (`id`, the build id
    // it had when it was traced, "" not known: another build's is looked in
    // by the name alone.)
    virtual std::string at(const std::string& module, const std::string& id, u64 addr, const std::string& symbol) = 0;
    // Of a program by its path, the function shown by this name.
    virtual std::string named(const std::string& program, const std::string& function) = 0;
    // A file the recording names by its end only ("src/a.cpp"), whole if it
    // can be found ("as it was" if not).
    virtual std::string whole(const std::string& file) = 0;
};

// What reads a recording is told: whether to stop, and how far it is.
struct TraceReading {
    std::stop_token stop;
    std::function<void(double)> progress;
    void at(double part) const {
        if (progress) progress(part);
    }
};

// A uftrace recording's files: the names there are, and one's bytes (which
// stay where they are while it is read; "" none).
struct UftraceFiles {
    std::vector<std::string> names;
    std::function<std::string_view(const std::string& name)> bytes;
};
bool looks_like_uftrace(std::string_view info);  // (its "info" file's first bytes)
bool read_uftrace(const UftraceFiles& files, FunctionSources* sources, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why);

bool looks_like_fxt(std::string_view head);
bool read_fxt(std::string_view bytes, FunctionSources* sources, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why);

// The files themselves (tracecpufiles.cpp, blit's own): the uftrace
// recording a path is or is in, "" if none (a folder, or a file in it, here
// or on another machine), one read; and a Fuchsia trace here, as it is or
// packed by gzip or zstd (false with *why empty: it is no such file).
std::string uftrace_folder_of(const std::string& path);
bool is_uftrace_folder(const std::string& path);  // (here only: asked as a folder is opened)
bool read_uftrace_folder(const std::string& folder, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why);
bool is_fxt_path(std::string_view path);  // (by its name: .fxt, .ftf, those packed)
bool read_fxt_file(const std::string& path, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why);

}  // namespace blit

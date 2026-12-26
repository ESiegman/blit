#pragma once
// Profiling a program: where its time goes, from the system's sampling
// profiler (perf on Linux, Instruments' Time Profiler through xctrace on
// macOS), run here or on another machine (remote.hpp); or where its memory
// comes from (the pages it touches first: perf's page faults, Instruments'
// Virtual Memory Trace), or where its threads wait (Instruments' System
// Call Trace; perf's context switches); and what was found:
// a call tree for the flame graph (of all its threads, and of each), each
// function's time, and the time on each line of source the samples could
// be traced to. A profile is kept in a file of its own (to_json), and read
// again from it.
//
// Nothing here draws or waits on the main thread: a ProfileJob records and
// reads on a thread of its own and says when it has something.
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "isasamples.hpp"

namespace blit {

struct ProfileFunc {
    std::string name;    // as the profiler gave it (demangled)
    std::string module;  // the program or library it is in (a path)
    std::string file;    // its source file, if known (another machine's: ssh://host/path)
    u32 line = 0;        // the first of its lines that samples were on (from 1; 0: none known)
    u64 self = 0;        // weight of the samples with it on top of the stack
    u64 total = 0;       // and of those with it anywhere in the stack
    bool own = false;    // in the program profiled, not a library
};

// One place in the call tree: a function, reached by the path above it.
struct ProfileNode {
    u32 func = 0;
    u32 parent = 0;
    u64 total = 0, self = 0;
    std::vector<u32> kids;  // the heaviest first
};

struct ProfileLine {
    u64 self = 0, total = 0;
    u64 hits = 0;  // times it ran, or launched a GPU's kernel, where the profiler counts them (line_profiler's, Proton's); 0: not counted
    u64 whole = 0;  // its function's time, where each line is timed with what it called (line_profiler's); 0: it is not
    bool operator==(const ProfileLine&) const = default;
};

// A thread, and what it ran: a call tree of its own in the profile's nodes.
struct ProfileThread {
    std::string name;  // as the profiler named it ("Main Thread", or the program's name)
    u64 id = 0;        // its number there
    u64 weight = 0, samples = 0;
    u32 root = 0;      // the root of its tree: a node like nodes[0], whose parent is 0 but is not one of its kids
};

struct Profile {
    // What was run, where, how.
    std::string program, args, backend, host;  // host empty: this machine
    std::string when;                          // the local time it was recorded ("14:03")
    u64 weight = 0;      // of every sample (the root's total)
    u64 samples = 0;
    double seconds = 0;  // from the first sample to the last
    u32 threads = 0;
    std::string unit;    // what a sample's weight counts ("ns", "bytes")
    std::string kind = "time";  // what was recorded: "time" on the CPU, "memory" first touched, "waiting"
    std::vector<ProfileFunc> funcs;
    bool own_said = false;  // which functions are the program's own is known (finish() leaves it; else those of the program's module are)
    std::vector<ProfileNode> nodes;  // [0]: the root, every sample
    std::vector<ProfileThread> by_thread;  // the heaviest first
    // Weight by source line: file -> line (from 1) -> weight.
    std::map<std::string, std::map<u32, ProfileLine>> lines;
    // Each sample in the order it came: when (seconds from the first), the
    // node it ended at in the whole tree and in its thread's, its thread (by
    // number) and its weight. What the timeline is drawn from, and what a
    // stretch of it is narrowed to (narrow_profile).
    struct Sample {
        double t = 0;
        u32 leaf = 0, thread_leaf = 0;
        u64 thread = 0, w = 0;
    };
    std::vector<Sample> timeline;
    // The heap over time (a heap profile's: massif's snapshots, heaptrack's):
    // when (in heap_unit: "s", or massif's "i" instructions or "B" bytes
    // allocated) and the bytes in use then. The memory lane is drawn from it.
    struct HeapPoint {
        double t = 0;
        u64 bytes = 0;
    };
    std::vector<HeapPoint> heap;
    std::string heap_unit;
    // GPU PC samples by instruction (rocprofv3's), for the ISA tab's columns; null: none.
    std::shared_ptr<const IsaSamples> isa;
    std::string output;  // what the program printed (its last 64 KB)
    std::string note;    // what the reader should know (no source lines found, ...)
    // What each instruction cost: the samples' innermost places in their
    // code, by function (funcs' index), then by address, each with its
    // weight. insn_base says what an address counts from: "symbol", the
    // function's start (perf's symoff); "image", the start of its image as
    // it was loaded (xctrace's address less its binary's load address).
    std::map<u32, std::map<u64, u64>> insns;
    std::string insn_base;
    // Where each thread ran: its weight on each CPU (by number), where the
    // profiler recorded it (perf record --sample-cpu); empty: not known.
    std::map<u64, std::map<u32, u64>> cpus;

    // Building it: a sample's frames, the innermost first, and the thread it was on.
    struct Frame {
        std::string_view name, module, file;
        u32 line = 0;
        u64 addr = ~0ull;  // where in its code the sample was (as insn_base says; ~0: not known): the innermost frame's
    };
    // (time: when it was taken, in seconds on any clock; negative: not known.)
    // (cpu: the CPU it was taken on; negative: not known.)
    void add(std::span<const Frame> frames, u64 weight, u64 thread = 0, std::string_view thread_name = {}, double time = -1, int cpu = -1);
    void finish();  // the kids in order, functions' lines

    // The functions, the heaviest by own time first.
    std::vector<u32> by_self() const;
    // Each function's own weight and total under one node (a thread's root):
    // what by_self and the functions' self and total are for the whole.
    void weights_under(u32 root, std::vector<u64>* self, std::vector<u64>* total) const;
    bool thread_root(u32 node) const;

    // As a file (JSON), and back.
    std::string to_json() const;
    static bool from_json(std::string_view text, Profile* out, std::string* err);

private:
    u32 add_path(u32 root, std::span<const Frame> frames, u64 weight, bool counts);
    std::unordered_map<std::string, u32> func_ids_;            // name + '\0' + module
    std::unordered_map<u64, u32> node_ids_;                    // parent << 32 | func
    std::unordered_map<u64, u32> thread_ids_;                  // a thread's number -> by_thread
    std::vector<u64> seen_;                                    // (a function counted once per sample)
    u64 sample_no_ = 0;
};

// The call tree turned over (bottom-up): its roots' kids are the functions
// time was spent in (their own time, each as much as it had), each of those
// with what called it above it, and so on out to the outermost caller; for
// all threads and for each. The functions, threads and lines are the same
// (their weights are the profile's: weights_under() on this tree would give
// the callers the time), and so are their indices.
Profile invert_profile(const Profile& p);

// The call tree of one function: every path to it merged, so that what it
// called is seen once with all of its time, whoever called it; for all
// threads and for each. The root weighs what the function did in all (its
// outermost call on a path: one inside it, a recursion's, is in its tree).
// The functions, threads and lines are the same, and so are their indices.
Profile focus_profile(const Profile& p, u32 func);

// The profile as it was between two times (seconds from its first sample)
// only: the same functions, nodes and threads, each weighing what its
// samples in that stretch weighed (and the functions' weights, the whole's
// and the threads', counted again from them). Its timeline is all of it.
Profile narrow_profile(const Profile& p, double t0, double t1);

// Two profiles of the same program compared, before and after: for each
// node of the later one's tree (all threads), the share of the earlier's
// weight the same path had (by its functions' names; -1 where it had no
// such path); and each function's own and total share before and after,
// those that changed most first, with those the later one no longer has.
// Two profiles compared: by what each spent (the earlier's weights in the
// later's terms: an 8x speedup is everything shrunk), or by the share of
// each one's whole (where the time went, whatever it came to). Profiles
// that count different things are compared by share only.
struct ProfileDiff {
    bool by_share = false, comparable = false;  // (comparable: both count the same unit)
    u64 weight_before = 0, weight_after = 0;
    std::string unit;
    std::vector<double> node_before;  // by the later profile's node (-1: a path the earlier had not)
    struct Row {
        u32 func = ~0u;     // the later profile's function (~0: one it no longer has)
        std::string name;   // (the earlier's name, for one that is gone)
        // As fractions: of each profile's own weight (by share), or all of
        // the later's (by what each spent).
        double self_before = 0, self_after = 0, total_before = 0, total_after = 0;
    };
    std::vector<Row> rows;
};
ProfileDiff diff_profiles(const Profile& before, const Profile& after, bool by_share = false);

// What blit's allocation sampler wrote (src/alloc/blit_alloc.c) read into
// two profiles: every sampled allocation by its stack, weighing its bytes,
// and those still held at the end. An address is named from `names` (atos
// or addr2line, which know the source lines) or else from the sampler's own
// lines (dladdr's symbol and image).
struct AllocName {
    std::string name, module, file;
    u32 line = 0;
};
bool parse_alloc(std::string_view text, const std::unordered_map<u64, AllocName>& names, Profile* all, Profile* held, std::string* err, std::stop_token stop = {});
// The sampler's lines that say where each address is: its image, that
// image's base, and the symbol dladdr found (empty: none).
struct AllocPlace {
    u64 base = 0;
    std::string image, symbol;
};
std::unordered_map<u64, AllocPlace> alloc_places(std::string_view text);
// Those lines' addresses named, with their source lines: by atos on a Mac,
// by addr2line elsewhere (each taken as a return address: the call before
// it named); the system's own images left out. (missing: that the one to
// name them with is not installed.)
std::unordered_map<u64, AllocName> addresses_named(std::string_view text, std::string* missing, std::stop_token stop = {});
// The same, each with the calls inlined at it too, innermost first.
std::unordered_map<u64, std::vector<AllocName>> addresses_named_inlined(std::string_view text, std::string* missing, std::stop_token stop = {});
// Whether a function is the allocator's own (malloc and its kin, operator
// new, the standard library's allocators), not what asked for the memory.
bool allocator_frame(std::string_view name);
// The library blit carries that is put in front of a program's allocator
// (src/alloc), written out where it can be loaded from, and the variable
// that loads it ("" with err: this blit has none, or it could not be).
std::string alloc_library(std::string* err);
inline constexpr const char* kAllocPreload =
#if defined(__APPLE__)
    "DYLD_INSERT_LIBRARIES";
#else
    "LD_PRELOAD";
#endif

// The two profilers' output read into a profile (prefix: put before every
// source path, "ssh://host" for one recorded on another machine).
// (scale: what one of perf's periods weighs, a page's bytes for page
// faults. xctrace's table says by its schema what it is: the Time
// Profiler's samples, the Virtual Memory Trace's faults of new memory, or
// the System Call Trace's calls, each weighing how long it took.)
// (lines: source lines perf left as "module[offset]", found elsewhere
// (perf_lines_found's addr2line), by perf_line_key(module, offset).)
// (stop: a reader asked to stop returns false within a line of what it reads.)
bool parse_perf_script(std::string_view text, const std::string& prefix, Profile* out, std::string* err, u64 scale = 1,
                       const std::unordered_map<std::string, std::string>* lines = nullptr, std::stop_token stop = {});
std::string perf_line_key(std::string_view module, u64 offset);
// Whether most of a profile's stacks are cut short (their outermost frame
// not where a program or a thread starts): perf's frame-pointer walk
// through code built without them.
bool stacks_cut(const Profile& p);
// (names: what atos said of the frames xctrace could not name, by address.
// by_shell: a shell was started, which became the program: its own first
// milliseconds are left out.)
struct XctraceName {
    std::string name;
    std::string file;  // (only where atos gave a whole path)
    u32 line = 0;
};
bool parse_xctrace(std::string_view xml, const std::string& prefix, Profile* out, std::string* err,
                   const std::unordered_map<u64, XctraceName>* names = nullptr, std::stop_token stop = {}, bool by_shell = false);
// The frames xctrace's export could not name ("<deduplicated_symbol>": the
// linker folded identical functions into one, and the trace kept no name
// for it), by binary: its path, where it was loaded, their addresses; for
// atos (`atos -o binary -l load addr...`) to name.
struct XctraceUnnamed {
    std::string binary;
    u64 load = 0;
    std::vector<u64> addrs;
};
std::vector<XctraceUnnamed> xctrace_unnamed(std::string_view xml, std::stop_token stop = {});
// atos's lines ("name (in image) (file:line)", or "name (in image) + 12";
// an address alone where it knew nothing), one for each of addrs, read into names.
void read_atos(std::string_view text, const std::vector<u64>& addrs, std::unordered_map<u64, XctraceName>* names);
// perf's context switches (each a sample where a thread stopped running)
// and the switches themselves (--show-switch-events), as samples of the
// stacks the threads waited on, each weighing the nanoseconds until its
// thread ran again (a thread preempted, not waiting, is left out).
std::string perf_waits_as_samples(std::string_view text, std::stop_token stop = {});

// What to record.
struct ProfileRequest {
    std::string program;            // its full path; another machine's: ssh://host/path
    std::string matlab;             // a MATLAB statement, run by program (MATLAB's matlab) under MATLAB's own profiler
    std::vector<std::string> args;
    std::vector<std::string> env;   // "NAME=value", given it on top of what it would have
    std::string cwd;                // where it runs (another machine's: ssh://host/path); empty: the program's folder
    std::string input;              // the file it reads as its stdin, on its own machine (ssh://host/path there); empty: it has none (not for a MATLAB statement)
    // A process already running, recorded from now until stopped (or it
    // ends): perf record -p, xctrace record --attach; program its name.
    // (Time, memory and waiting only; args, env, cwd and input not used.)
    i64 pid = 0;
    u32 frequency = 999;            // samples a second
    bool dwarf = false;             // perf: walk stacks with DWARF (for code built without frame pointers)
    // What is recorded: time on the CPU; memory, as the pages it touches
    // first (new memory, where it was first written); or time spent
    // waiting (in system calls on macOS; off the CPU on Linux, which needs
    // kernel.perf_event_paranoid at 1 or lower).
    // Or (here only) every allocation, sampled by bytes, through blit's own
    // allocator in front of the program's (src/alloc): what was allocated,
    // and what was still held when it ended.
    // Or (a program with HIP's code for the GPU in it) the GPU's: a trace
    // by rocprofv3 (each kernel dispatch and memory copy, as rocpd: the
    // Profile tab's GPU time); its PCs sampled by rocprofv3 (each sample
    // where a kernel was, by source line); or its counters by
    // rocprof-compute, profiled and analyzed (the analysis database, for
    // the Compute tab). Kept beside the project, on the program's machine.
    // Or (a Python program only) each line's time, by line_profiler; every
    // call on a timeline, by VizTracer (a trace, kept beside the project on
    // the program's machine); or the objects still held at the end, by what
    // holds them, with the reference cycles made. A Python program's
    // kWaiting is its threads' waits for the interpreter lock and others.
    enum Kind : u8 { kTime, kMemory, kWaiting, kAllocations, kGpuTrace, kGpuSamples, kGpuCounters, kPyLines, kPyTrace, kPyObjects, kKinds };
    Kind kind = kTime;
    static bool gpu(Kind k) { return k >= kGpuTrace && k <= kGpuCounters; }
    static bool python_only(Kind k) { return k >= kPyLines && k <= kPyObjects; }
    bool gpu() const { return gpu(kind); }
    // The GPU's tools there, as init.lua's blit.gpu.engines has them for
    // that machine: "rocprofv3", "rocprof_compute", "analyze" (rocprof-compute's
    // analyze step, which may want a Python of its own), each the words a
    // command starts with. Those not given: the tool by its name, ROCm's
    // /opt/rocm/bin after the PATH.
    std::map<std::string, std::vector<std::string>> engines;
    // What reads rocprofv3's results (its rocpd database; its PC samples,
    // with the kernels traced beside them), here or ssh://host/...:
    // profread.hpp's read_profile_file, which this library does not have.
    bool (*reader)(const std::string& path, std::stop_token stop, Profile* out, std::string* why) = nullptr;
    // What is to be said first of a profile of this program ("": nothing):
    // asked on the recording's thread, once it is read (it may read all of
    // the program).
    std::string (*check)(const std::string& program) = nullptr;
    std::string keep;  // where the GPU's results, or VizTracer's trace, are kept, on the program's machine (no ssh://); empty: the working directory's .blit/profiles/gpu (or /trace)
    // A Python program (a .py file, or "-m module"): the words, for a shell,
    // that run its Python (the project's). Its time is recorded by Tachyon
    // (Python 3.15's profiling.sampling) where that Python has it, else by
    // py-spy; its memory by memray (its high-water mark's allocations). What
    // they write is read by `reader`. Empty: not a Python program.
    std::string python;
    // What runs it for the kinds blit measures from inside it (each line's
    // time, waiting, objects): pyrun.hpp's pyrun_helper(), a Python program;
    // and the project's folder there, whose files are the project's own.
    std::string python_helper, python_root;
};

// What grep looks for in a program with HIP's code for the GPU: the name
// of the .hipFatBinSegment section clang gives every HIP program (its code
// compressed or not). Written so that it does not match itself: blit's own
// program, which has this text and the words ".hip_fatbin" in it, is not
// a HIP program.
inline constexpr const char* kHipProgramMark = "hipFatBinSegmen[t]";

// The program has HIP's code for the GPU in it (kHipProgramMark), here or on
// another machine. (It waits for the machine's connection: a worker's call.)
bool program_has_gpu_code(const std::string& program);

// Records a program and reads what was recorded, on a thread of its own.
class ProfileJob {
public:
    enum State { kStarting, kRecording, kReading, kDone, kFailed };

    ProfileJob(ProfileRequest r, std::function<void()> notify);
    ~ProfileJob();  // stops it, and waits
    void stop();    // the recording ends here (and the program with it), and what was recorded is read

    State state() const;
    std::string status() const;  // what it is doing, in a few words
    double elapsed() const;      // seconds since the recording started
    std::shared_ptr<Profile> result() const;
    std::shared_ptr<Profile> held() const;  // (allocations: what was still held at the end)
    std::string database() const;  // (GPU counters: the analysis database made, ssh://host/... for another machine's)
    std::string trace() const;     // (VizTracer's: the trace made, likewise)
    std::string report() const;    // (what python_helper wrote of a program's waits or objects, as it wrote it)
    std::string error() const;
    const ProfileRequest& request() const { return req_; }

    struct Impl;

private:
    ProfileRequest req_;
    std::unique_ptr<Impl> impl_;
};

// A recording the profilers keep, made elsewhere: perf's perf.data (its
// first bytes "PERFILE2"), Instruments' .trace (a folder); here or another
// machine's (ssh://host/path), read there by perf script, by xctrace's
// export (its Time Profiler's table, else its Virtual Memory Trace's, else
// its System Call Trace's).
bool is_recording(std::string_view path, std::string_view head);
bool read_recording(const std::string& path, std::stop_token stop, Profile* out, std::string* why);

// How a recorded program crashed, in a sentence ("": it did not, as far as
// can be told): by the status it ended with (a shell's: 128 and the signal;
// -1: not known, as for Instruments, whose own the status is) and by what
// it printed, which alone is no crash: a program may print of others'.
std::string crash_said(std::string_view out, int status);

// `perf stat -j`'s lines (a JSON object each: an event's count, its unit,
// the share of the run it was counted for, and perf's metric of it) as a
// table's TSV: Event, Count, Unit, Running %, Metric. Empty: none in it.
std::string perf_stat_tsv(std::string_view text);

// Which profiler a machine has, in a word ("perf", "xctrace"), by what
// `uname -s` says there.
const char* profiler_for(std::string_view system);

// A function's disassembly (objdump -d -l's, from its first instruction to
// its last; GNU's or LLVM's) with what each instruction cost, a column of
// each one's share of what the function's own samples were on, then its
// weight in `unit`, before it. costs: Profile::insns' for the function;
// image_base: its addresses count from the image's start, which is at
// `image_start` in the disassembly's addresses (else from the function's
// first instruction). matched: the weight the instructions had of it.
std::string annotate_insns(std::string_view disasm, const std::map<u64, u64>& costs, bool image_base, u64 image_start, std::string_view unit, u64* matched);
// A symbol's place in `nm -n -C`'s list (its address, and the next one's:
// where it ends); `name` as a profile has it (Mach-O's _ before a C name
// is let be, a C++ name matched without its parameters if it has to be).
bool nm_symbol(std::string_view nm, std::string_view name, u64* start, u64* end);
// `otool -l`'s __TEXT segment's vmaddr (0x100000000 for a program): where a
// Mach-O image's addresses start.
u64 otool_text_vmaddr(std::string_view otool);

}  // namespace blit

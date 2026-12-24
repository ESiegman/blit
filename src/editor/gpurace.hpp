#pragma once
// Races between the CPU and the GPU ("Find races between the CPU and the
// GPU"): two accesses to memory they share, one of them a write, with
// nothing that makes the later one wait for the earlier. A project is built
// again in a folder of its own with a checker in it and run; what the
// checker wrote is read here into pairs, each with both its places and the
// wait that is missing, for the Problems tab and a page.
//
// The checkers are rows of gpu_race_checkers(): blit's own, a recorder
// compiled into the program (src/editor/gpurace/, which says how it works;
// HIP and CUDA), and LLNL's Scabbard (HIP; gpuracescab.cpp reads its report).
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"

namespace blit {

struct GpuRacePlace {
    std::string file, function;  // (file: in full, once gpurace_places found it)
    u32 line = 0, col = 0;
};

// One of a pair: a line of the CPU's, or a kernel, copy or fill given to a
// stream.
struct GpuRaceAccess {
    bool gpu = false, write = false, atomic = false;
    bool known = true;     // (false: a checker that saw one side only)
    bool guessed = false;  // a kernel's use of the memory taken from its types, not its code
    std::string call;      // the runtime's function it was given with (hipLaunchKernel, cudaMemcpyAsync)
    std::string kernel;    // the kernel, as the source names it ("": a copy, a fill)
    i64 stream = -1;       // the GPU's: a number of its own (0 the default stream, -1 not known)
    std::string queue;     // the stream as the source names it ("": not known)
    i64 thread = 0;        // the CPU's: a number (0 the main thread)
    bool event_after = false;   // an event was recorded on the stream after it
    bool waited_after = false;  // a thread has waited for it, though the other access was not told
    GpuRacePlace at;            // the line that reads or writes: the CPU's, or the kernel's own
    GpuRacePlace from;          // the GPU's: the line that gave it to the stream
    std::vector<GpuRacePlace> stack;  // the calls to `at` (the CPU's) or `from` (the GPU's), the innermost first
};

struct GpuRacePair {
    GpuRaceAccess first, second;  // as the program gives them: the second is the one that should have waited
    GpuRacePlace fix;             // the line the wait goes before, where it is not the second's own: the call that leads to it, in the function that gave the first to the GPU
    std::string allocated;        // what made the memory (hipMallocManaged, "global")
    std::string name;             // its own name, a variable's
    u64 size = 0, byte = 0;       // its size, and where in it they met
    GpuRacePlace made;            // where it was made
    std::vector<GpuRacePlace> made_stack;
    bool certain = true;  // (false: the checker says it may be one)
    u64 times = 1;
};

struct GpuRaceReport {
    std::string checker, program, folder;  // (folder: the run's, "" none)
    std::vector<GpuRacePair> pairs;
    bool counted = false;  // the numbers below are the checker's
    u64 launches = 0, copies = 0, waits = 0, streams = 0;
    bool ended = true;      // (false: the program stopped before its end, so there may be more)
    int status = 0;         // what it ended with
    bool cpu_only = false;  // races between the CPU's own threads were seen too, which are not listed
    std::vector<std::string> by_types;  // kernels whose code was not read: a const pointer counts as read, another as written
    std::vector<std::string> unseen;    // kernels, and other ways to give the GPU work, that could not be followed
    std::string error;
};

struct GpuRaceChecker {
    const char* id;     // "blit", "scabbard"
    const char* name;
    const char* tells;  // for a list to choose from
    const char* file;   // the report it leaves in the run's folder
    bool (*wrote)(std::string_view report);
    GpuRaceReport (*read)(std::string_view report);
};
const std::vector<GpuRaceChecker>& gpu_race_checkers();
// A report of any of theirs (error set: it is none).
GpuRaceReport gpurace_read(std::string_view text);
bool gpurace_is_scabbard(std::string_view text);  // (gpuracescab.cpp)
GpuRaceReport gpurace_read_scabbard(std::string_view text);

// The report's files as the project has them: `tree`, a copy of it that was
// built ("": none), made `root` again; a short name found in one of `dirs`
// (where the compilers ran); of each stack, the innermost line in the
// project. `prefix` ("ssh://host") goes before a full path on another
// machine. `text`: a file's text ("": none). The streams are then named as
// the lines that use them do, and the pairs of the same two lines made one.
struct GpuRaceWhere {
    std::string root, tree, prefix;
    std::vector<std::string> dirs;
};
void gpurace_places(GpuRaceReport* r, const GpuRaceWhere& where, const std::function<std::string(const std::string&)>& text);
// The stream a launch or a copy on `line` is given ("": the line does not
// say): `f<<<grid, block, 0, s>>>(…)`: "s", `hipMemcpyAsync(a, b, n, kind, s)`: "s".
std::string gpurace_queue(std::string_view line, const std::string& call, const std::string& kernel);

// The line of the second access, what is wrong in a few words, and the wait
// that is missing.
const GpuRacePlace& gpurace_at(const GpuRacePair& p);
std::string gpurace_what(const GpuRacePair& p);
std::string gpurace_wait(const GpuRacePair& p, bool at_it = false);  // (at_it: said at the line it goes before)
std::vector<BuildProblem> gpurace_problems(const GpuRaceReport& r);
std::string gpurace_headline(const GpuRaceReport& r);
std::string gpurace_page(const GpuRaceReport& r, const std::string& root);

// ---- the run

struct GpuRacePlan {
    std::string checker = "blit";
    std::string root;     // the project's folder (paths as its machine has them)
    std::string dir;      // the run's folder, in it
    std::string program;  // relative to the CMake build folder, or to `root`
    std::string args;     // its arguments, as a shell line
    std::string cwd;      // where it runs ("": beside it)
    std::string build;    // the command that builds it ("": CMake does)
    std::string cache;    // CMake's: the CMakeCache.txt of the folder it is built in now, and that folder
    std::string cache_dir;
    std::string target;    // CMake's target ("": all)
    std::string scabbard;  // where Scabbard is (blit.opt.gpu.scabbard_path)
};
// The files of a run by their names in its folder; `sh run.sh` builds and
// runs it, and leaves the checker's report, or `why` it could not.
std::map<std::string, std::string> gpurace_files(const GpuRacePlan& p);
// The cache a build folder was configured with, as a script for cmake -C
// that configures another the same way, with the checker (`dir`) in it.
std::string gpurace_cmake(std::string_view cache, const std::string& cache_dir, const std::string& dir, const std::string& checker);

}  // namespace blit

#pragma once
// Why a build is slow, from what is known of it: Ninja's log and graph
// (ninjalog.hpp), the files each compile read, Clang's -ftime-trace where
// the build wrote it, and, for any compiler, what it says when asked to
// read a header alone (timed). From these: the headers that cost the most,
// what a precompiled header and a unity build would save each target, and
// the page that says so.
//
// Nothing here runs a program: how long the compiler takes comes from the
// SlowTimer given (appslowbuild.cpp's runs the build's own commands; the
// tests' are made up). What a compiler wants on its command line to make
// and use a precompiled header is a row of kPchWays, and how a build
// system is told to, a row of kBuildSystems: another is another row.
#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "compiletimes.hpp"
#include "ninjalog.hpp"

namespace blit {

// ---------------------------------------------------------------- what was compiled

// Files by their whole paths, each once in SlowBuild::files.
struct FileSet {
    std::vector<std::string_view> paths;  // sorted
    bool contains(std::string_view path) const { return std::ranges::binary_search(paths, path); }
};

// A file the build compiles.
struct SlowUnit {
    std::string out, source, dir;  // what it makes (as Ninja names it), its source (a whole path), the folder its command runs in
    std::vector<std::string> words;  // its command
    std::string group;               // the target it is of, with the flags it shares with the others of its group
    std::string target;              // that target's name ("": not known by the build folder's layout)
    double seconds = 0;              // its last compile's
    FileSet reads;                   // the files that read (the source not among them, nor what a precompiled header it uses brought)
    bool pch = false;                // it uses a precompiled header
    bool makes_pch = false;          // it makes one
};

// The target an object is of by where the build system puts it
// (CMakeFiles/NAME.dir/..., Meson's NAME.p/...): "" if it does not say.
std::string build_target_of(std::string_view out);
// Whether a command compiles one C, C++, Objective-C or CUDA source, which
// (as written), and what it makes.
bool compile_words(const std::vector<std::string>& words, std::string* source, std::string* out);
// Every compile there is a command for and a time of, grouped. `commands`:
// a compile_commands.json's text (`ninja -t compdb` prints one). `files`
// has the paths their reads are of: it must outlive them.
std::vector<SlowUnit> slow_units(std::string_view commands, const std::vector<NinjaStep>& steps, const std::map<std::string_view, std::vector<std::string_view>>& deps,
                                 const std::string& dir, std::set<std::string>* files);

// ---------------------------------------------------------------- its #include lines

// A header as a file names it, found among those the compiles read: what
// to write after #include to get it from anywhere ("<vector>", or a whole
// path in quotes), and its whole path.
struct HeaderUse {
    std::string spelled, path;
};
struct FileUses {
    std::vector<HeaderUse> headers;
    u64 bytes = 0;  // the file's size
};
// Each file read (the sources, the project's headers under `root`, the
// system's) with the headers it includes. `read`: a file's text (false:
// cannot be read).
std::map<std::string, FileUses> header_uses(const std::vector<SlowUnit>& units, const std::string& root, const std::function<bool(const std::string&, std::string*)>& read);

// ---------------------------------------------------------------- how long the compiler takes

// A compile as Clang's -ftime-trace has it: in seconds, in all, in the
// front end and in the back, and each file read, within which other (-1: the
// source itself).
struct TraceCompile {
    struct Source {
        std::string path;
        double seconds = 0;
        i32 in = -1;
    };
    double seconds = 0, front = 0, back = 0;
    std::vector<Source> sources;
};
// `dir`: the folder it ran in, for its relative paths.
bool trace_compile_read(std::string_view json, const std::string& dir, TraceCompile* out);

// How a compiler makes a precompiled header and uses it.
struct PchWay {
    std::string_view compiler;                   // "GCC", "Clang"
    std::string_view suffix;                     // of the file made, after the header's name
    std::string_view use;                        // the option that uses it
    bool use_made = false;                       // it names the file made (else the header, found beside it)
};
// The compiler a command runs, by its program's name and what its
// --version says (null: neither says one that is known).
const PchWay* pch_way(std::string_view program, std::string_view version);

// A compile command turned into one that reads another file with the same
// flags: its launcher (ccache), source, outputs, dependency files, module
// maps, traces and precompiled header left out, warnings off.
std::vector<std::string> probe_words(const std::vector<std::string>& words, const std::string& source);
// Why a compiler did not do as asked, in its own words: its first warning
// or error, without the folder of the file it names. kPchNotUsed, the error
// a header made to fail gives (SlowTimer::precompiled), says nothing by itself.
constexpr std::string_view kPchNotUsed = "the precompiled header was not used";
std::string compiler_said(std::string_view output);
// The extension a probe's file takes for the compiler to read it as `source`'s language.
std::string probe_ext(const std::string& source);

// How long the compiler takes, as a unit of the build is compiled.
struct SlowTimer {
    virtual ~SlowTimer() = default;
    // Seconds to read these #includes ("<vector>", "\"/p/a.hpp\"") and
    // nothing more, the compiler's own start with it (none of them: that
    // alone). Negative: they do not compile alone.
    virtual double read(const SlowUnit& like, const std::vector<std::string>& includes) = 0;
    // The same through a precompiled header of them: seconds to make it
    // (`make`) and to start with it (`load`). False: it cannot be made or
    // used, and what the compiler says of it (`why`, where it says anything).
    virtual bool precompiled(const SlowUnit& like, const std::vector<std::string>& includes, double* make, double* load, std::string* why) = 0;
    // Whether to leave the rest: stopped, or more than this share (0 to 1)
    // of the time there is for all of it has gone.
    virtual bool enough(double share) = 0;
    // What is timed now, of how many (a progress to show).
    virtual void doing(const std::string& what) = 0;
};

// ---------------------------------------------------------------- what it comes to

struct HeaderCost {
    std::string path;
    std::string spelled;
    u32 files = 0;     // compiles that read it
    double each = 0;   // seconds to read it with all it includes, once
    double own = 0;    // of those, its own: less the project's headers and the others it names
    bool outside = false;  // not the project's: its `own` is all of it
    double all() const { return own * files; }
};

// What a precompiled header would save a target.
struct PchAdvice {
    std::string target;
    size_t units = 0;
    double seconds = 0;                // its files' compiles
    std::vector<std::string> headers;  // to put in it (paths, or "<vector>")
    double read = 0, make = 0, load = 0;  // seconds: read by each file, made once, loaded by each file
    double saved = 0;                  // of compiling, a whole build
    bool has = false;                  // it has one already
    std::string no;                    // why there is no number
};
// What a unity build (its sources compiled `batch` at a time) would save a target.
struct UnityAdvice {
    std::string target;
    size_t units = 0, batch = 0, batches = 0;
    double seconds = 0;
    double saved = 0;
    bool has = false;
    std::string no;
};

struct SlowBuild {
    std::string root, dir, system;  // the project's folder, the build's, what made it ("cmake", "meson", "")
    std::vector<NinjaStep> steps;
    BuildPath path;
    bool graph = false;  // Ninja said what waits for what
    std::set<std::string> files;  // every file a compile read
    std::vector<SlowUnit> units;
    std::map<std::string, FileUses> uses;
    std::map<std::string, TraceCompile> traces;  // by SlowUnit::out
    CompileGrowth growth;
    std::string compiler;  // whose times the headers' are, in words

    bool timed = false;       // the headers' costs and the advice are in
    bool by_trace = false;    // the costs are from the traces
    std::vector<HeaderCost> headers;  // the most in all first
    size_t untimed = 0;       // headers left out: no time left
    std::vector<std::string> alone;   // headers that do not compile by themselves
    std::vector<PchAdvice> pch;
    std::vector<UnityAdvice> unity;
    std::vector<std::string> notes;   // what is missing, a line each

    double compiling() const;  // seconds, every unit's
    double at_once() const;    // compiles that ran at once, on average
};

// The headers' costs from the traces (as many units have one as make it
// the better answer: more than half), without running anything.
bool slow_headers_traced(SlowBuild* b);
// The headers' costs (unless traced) and the advice, timed.
void slow_build_time(SlowBuild* b, SlowTimer& t);

// A page's tables with their columns lined up: it is read as it is written.
std::string page_lined_up(std::string_view page);

// It as a page of Markdown. `now`: seconds since 1970.
std::string slow_build_markdown(const SlowBuild& b, i64 now);

}  // namespace blit

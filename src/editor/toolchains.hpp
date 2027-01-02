#pragma once
// The toolchains this machine has, as blit --doctor and "Show the
// toolchains and PATH" (appdoctor.cpp) report them: each compiler,
// debugger and build tool PATH finds, with its version and every other
// copy PATH would find after it; those PATH does not find, and whether blit
// has a way to install them; versions that should agree and do not
// (gcc and g++, clang and clangd, rustc and cargo, python3 and pip3, a
// build folder's C and C++ compilers); PATH's own faults (an empty entry,
// which is the current folder, a relative one, a folder that is not
// there, one given twice); and the programs and libraries one folder of
// PATH, LD_LIBRARY_PATH or DYLD_LIBRARY_PATH hides in another.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A program looked for on PATH: every copy, the first the one that runs;
// what it says of its version (its first line) and the number in that.
struct ToolSeen {
    std::string name;
    std::vector<std::string> paths;
    std::string said;
    std::string version;
};

// Two that should agree and do not, or one that is not what its name says
// (gcc that is Apple's clang).
struct ToolMismatch {
    std::string what;  // "clang 17.0.0, clangd 21.1.2"
    std::string why;   // what goes wrong because of it
};

// A program or library in more than one folder of a search path: every
// folder it is in, the first the one that is used.
struct Shadowed {
    std::string name;
    std::vector<std::string> dirs;
};

// A search path's own faults, and what it hides.
struct SearchPathSeen {
    std::string var;                    // "PATH", "LD_LIBRARY_PATH"...
    std::vector<std::string> dirs;      // as it lists them
    std::vector<std::string> faults;    // "an empty entry: the current folder"...
    std::vector<Shadowed> shadowed;     // (by name)
};

// A build folder's compilers, as its CMakeCache.txt names them.
struct BuildCompilers {
    std::string dir;
    std::string c, cxx;                 // paths ("": none named)
    std::string c_said, cxx_said;       // their first lines
};

// A program looked for and not on PATH.
struct ToolAbsent {
    std::string name;
    bool installs = false;              // blit has a way to install it on this machine
};

struct ToolchainReport {
    std::vector<ToolSeen> tools;        // those found
    std::vector<ToolAbsent> absent;     // those not, in the order they are looked for
    std::vector<ToolMismatch> mismatches;
    std::vector<SearchPathSeen> paths;  // PATH, then the libraries'
    std::vector<BuildCompilers> builds;
};

// What runs a program with one argument and gives back what it said, both
// streams (`path` is a full path).
using ToolRun = std::function<std::string(const std::string& path, const std::string& arg)>;
std::string tool_run(const std::string& path, const std::string& arg);  // (5 s at most)

// The programs looked for, and the argument that makes each say its version.
struct ToolAsked {
    const char* name;
    const char* arg;
};
const std::vector<ToolAsked>& toolchain_tools();

// The first version number in what a program said ("Apple clang version
// 17.0.0 (clang-1700.0.13.5)" -> "17.0.0"; "Python 3.12.4" -> "3.12.4";
// "go version go1.23.1 darwin/arm64" -> "1.23.1"). "": none.
std::string version_in(std::string_view said);

// Each of the programs found on `path`, asked its version through `run`.
std::vector<ToolSeen> tools_seen(const std::vector<ToolAsked>& asked, const std::string& path, const ToolRun& run);

// The versions that should agree and do not, among the tools and builds.
std::vector<ToolMismatch> tool_mismatches(const std::vector<ToolSeen>& tools, const std::vector<BuildCompilers>& builds);

// PATH's faults and the programs one of its folders hides in another.
SearchPathSeen path_seen(const std::string& value);

// A library path's faults (`var` names it) and the libraries one of its
// folders hides in another of its folders or in `system_dirs` (where the
// loader looks without it), libfoo.so.1 and libfoo.dylib by their file name.
SearchPathSeen libs_seen(const std::string& var, const std::string& value, const std::vector<std::string>& system_dirs);

// The loader's own folders here (Linux: ld.so.conf's, then /lib and
// /usr/lib; macOS: /usr/local/lib and /usr/lib).
std::vector<std::string> system_lib_dirs();

// A CMakeCache.txt's compilers ("": none named).
void cmake_cache_compilers(std::string_view cache, std::string* c, std::string* cxx);

// The build folders of a project (`root` itself, or a folder in it, with a
// CMakeCache.txt), their compilers asked their versions through `run`.
std::vector<BuildCompilers> builds_seen(const std::string& root, const ToolRun& run);

// Those asked for and not among the ones seen; `installs`: whether blit has
// a way to install one (install.hpp, which this file is below).
std::vector<ToolAbsent> tools_absent(const std::vector<ToolAsked>& asked, const std::vector<ToolSeen>& seen, const std::function<bool(const std::string& name)>& installs);

// All of it, for this environment (and the project at `root`, if given).
ToolchainReport toolchain_report(const std::string& root, const ToolRun& run = tool_run, const std::function<bool(const std::string& name)>& installs = {});

// The report as text, each section under a heading in a column of
// `indent` (blit --doctor's: 12, "toolchains  " beside the rest).
// `absent_at`: given the line each of r.absent is on, from 0.
std::string toolchain_text(const ToolchainReport& r, size_t indent, std::vector<size_t>* absent_at = nullptr);

}  // namespace blit

#pragma once
// Profile-guided optimization and BOLT for a CMake project's program: a
// Release build as it is (the baseline), one instrumented
// (-fprofile-generate), run on a training workload (the run
// configuration's program and arguments), then built again with the
// profile (-fprofile-use: clang's .profraw merged by llvm-profdata, GCC's
// .gcda read where they were written, the same folder); on Linux, where
// llvm-bolt is installed, that binary instrumented by BOLT, run again and
// laid out by its profile. Each is timed on the same workload, and a page
// compares them.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PgoPlan {
    std::string source;     // the project's folder (CMake's source folder)
    std::string out;        // where the builds go ("build-pgo" in it)
    std::string program;    // the program, relative to a build folder ("app", "bin/app")
    std::string args;       // its arguments, as a shell line
    std::string cwd;        // where it runs ("" the source folder)
    std::string cxx, cc;    // the compilers CMake's cache names ("" its defaults)
    std::string generator;  // CMake's generator ("" its default)
    std::string target;     // the CMake target that makes it ("" all)
    int runs = 3;           // timed runs of each
    bool bolt = false;      // and BOLT after (Linux, llvm-bolt installed)
};
// A CMakeCache.txt's value ("CMAKE_CXX_COMPILER:FILEPATH=/usr/bin/c++": its value), "" none.
std::string cmake_cache_get(std::string_view cache, std::string_view key);
// The build folder a program is in: the nearest above it with a
// CMakeCache.txt, its text in *cache; "" for none (a Python module's "-m
// pkg.main", MATLAB, a program CMake did not make).
std::string cmake_folder_of(const std::string& program, std::string* cache);
// The shell script that does it all, in order, saying each step
// ("== baseline"), the times written to OUT/times.txt ("base NS").
std::string pgo_script(const PgoPlan& p);
// times.txt: each variant's runs, in nanoseconds.
std::map<std::string, std::vector<double>> pgo_times(std::string_view text);
// The page: each variant's median time, and how much faster than the baseline.
std::string pgo_markdown(const std::map<std::string, std::vector<double>>& times, const PgoPlan& p, std::string_view compiler);

}  // namespace blit

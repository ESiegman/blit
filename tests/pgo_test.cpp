// PGO and BOLT (pgo.hpp): CMake's cache read, the script's steps in order
// (the drive test runs it with real CMake and GCC; clang's branch was run
// by hand: 21.7 ms to 18.1 ms on tests/drive/cxx.py's workload), the
// times read, the page.
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "pgo.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const char* cache = "# comment\nCMAKE_CXX_COMPILER:FILEPATH=/usr/bin/clang++\nCMAKE_CXX_COMPILER_AR:FILEPATH=/usr/bin/llvm-ar\nCMAKE_GENERATOR:INTERNAL=Ninja\r\nCMAKE_HOME_DIRECTORY:INTERNAL=/p\n";
    check("a value", cmake_cache_get(cache, "CMAKE_CXX_COMPILER"), "/usr/bin/clang++");
    check("not a longer key's", cmake_cache_get(cache, "CMAKE_CXX_COMPILER_AR"), "/usr/bin/llvm-ar");
    check("its line's end", cmake_cache_get(cache, "CMAKE_GENERATOR") + "|" + cmake_cache_get(cache, "CMAKE_HOME_DIRECTORY") + "|" + cmake_cache_get(cache, "NOPE"), "Ninja|/p|");
    {  // The build folder a program is in, and what is no program CMake made.
        std::string top = (std::filesystem::temp_directory_path() / "blit-pgo-XXXXXX").string(), text;
        if (!::mkdtemp(top.data())) return std::perror("mkdtemp"), 1;
        std::filesystem::create_directories(top + "/build/src/bin");
        std::ofstream(top + "/build/CMakeCache.txt") << cache;
        const std::string found = cmake_folder_of(top + "/build/src/bin/app", &text);
        check("the nearest folder above with a cache", found, top + "/build");
        check("its text", text, cache);
        for (const char* program : {"-m pkg.main", "matlab", "bin/app", "/app", ""}) {
            const std::string none = cmake_folder_of(program, &text);
            check("none: said, not looked for without end", none + text, "");
        }
        std::filesystem::remove_all(top);
    }
    PgoPlan p;
    p.source = "/p", p.out = "/p/build-pgo", p.program = "bin/app", p.args = "--n 5", p.cxx = "/usr/bin/clang++", p.generator = "Ninja", p.target = "app", p.bolt = true;
    const std::string s = pgo_script(p);
    size_t at = 0;
    std::string order;
    for (const char* step : {"== baseline", "\"\\\"-fprofile-generate=$O/prof\\\"\"", "== training run", "xcrun -f llvm-profdata", "\"$PROFDATA\" merge", "\\\"-fprofile-use=$O/prof\\\" -fprofile-partial-training", "== optimized",
                             "-instrument", "-reorder-blocks=ext-tsp", "timed base", "timed pgo", "bolt $((c-a))"}) {
        const size_t f = s.find(step, at);
        order += f == std::string::npos ? std::string("[missing ") + step + "] " : "";
        if (f != std::string::npos) at = f;
    }
    check("the steps, in order", order, "");
    check("the generator and target", s.find("-G 'Ninja'") != std::string::npos && s.find("--target 'app'") != std::string::npos ? "yes" : "no", "yes");
    check("BOLT's output named by the program's own name", s.find("-o \"$O/bolt/\"'app'") != std::string::npos ? "yes" : s, "yes");
    check("its arguments", s.find("\"$@\" --n 5 >/dev/null") != std::string::npos ? "yes" : "no", "yes");
    const auto t = pgo_times("base 20000000\nbase 22000000\nbase 21000000\npgo 18000000\npgo 17000000\npgo 19000000\nbolt 16000000\n");
    check("the times", std::to_string(t.at("base").size()) + " " + std::to_string(t.at("pgo").size()) + " " + std::to_string(t.at("bolt").size()), "3 3 1");
    const std::string md = pgo_markdown(t, p, "clang (/usr/bin/clang++)");
    check("the page", md.substr(md.find("| Build")),
          "| Build | Time | Against the baseline |\n|---|---:|---:|\n| Release (the baseline) | 21.0 ms | \xE2\x80\x94 |\n| With the profile (PGO) | 18.0 ms | +14.3% (1.17x) |\n"
          "| PGO, then BOLT | 16.0 ms | +23.8% (1.31x) |\n\nA plus is faster. The builds are in /p/build-pgo (base, pgo, bolt); a short or noisy workload says little, and the profile is only as good as the training run is like real use.\n");
    check("no times", pgo_markdown({}, p, "").substr(pgo_markdown({}, p, "").find("No times")), "No times were written: the build or the runs failed (the terminal has why).\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("pgo: all passed\n");
    return failed ? 1 : 0;
}

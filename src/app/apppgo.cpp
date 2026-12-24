// "Build with profile-guided optimization (PGO, BOLT)" (pgo.hpp): the run
// configuration's program, if a CMake build makes it, built as it is,
// instrumented, trained on the configuration's arguments, built with the
// profile (and laid out by BOLT where it can be), each timed; a page
// compares them.
#include "apppgo.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "pgo.hpp"
#include "remote.hpp"

namespace blit {

void PgoFeature::run() {
    const BuildTask* rc = build_.run_config();
    if (!rc || rc->program.empty()) return status_.notify("PGO trains on the run configuration's program: .blit/run.json has none (\"Edit the run configurations\")", 1);
    const std::string program = rc->program;
    if (is_remote(program) || is_remote(workspace_.build_root())) return status_.notify("PGO: a project on this machine, for now", 1);
    // The CMake build folder that makes it: the nearest above it with a CMakeCache.txt.
    std::string cache;
    const std::string dir = cmake_folder_of(program, &cache);
    if (dir.empty()) return status_.notify(program + " is not made by a CMake build (no CMakeCache.txt above it): PGO here builds CMake projects", 1);
    PgoPlan p;
    p.source = cmake_cache_get(cache, "CMAKE_HOME_DIRECTORY");
    if (p.source.empty()) return status_.notify(dir + "/CMakeCache.txt names no source folder", 1);
    p.out = p.source + "/build-pgo";
    p.program = program.substr(dir.size() + 1);
    p.args = rc->args;
    p.cwd = rc->cwd.empty() ? std::string() : (rc->cwd.starts_with("/") ? rc->cwd : workspace_.build_root() + "/" + rc->cwd);
    p.cxx = cmake_cache_get(cache, "CMAKE_CXX_COMPILER");
    p.cc = cmake_cache_get(cache, "CMAKE_C_COMPILER");
    p.generator = cmake_cache_get(cache, "CMAKE_GENERATOR");
    p.target = program.substr(program.rfind('/') + 1);
    p.bolt = true;
    if (!build_.run_config_trusted()) return;
    const std::string script = cache_dir() + "/pgo.sh";
    std::string why;
    (void)fs_mkdirs(cache_dir(), &why);  // (what is made in it says if this failed)
    if (!fs_write(script, pgo_script(p), &why)) return status_.notify("Cannot write " + script + ": " + why, 1);
    tasks_.run_command(p.source, "sh " + sh_word(script), "PGO: " + p.target, [this, p](int status) {
        if (status == TaskRunner::kClosed) return status_.notify("PGO stopped: its terminal was closed", 1);
        std::string times, about;
        fs_read(p.out + "/times.txt", &times, 1u << 20);
        fs_read(p.out + "/about.txt", &about, 4096);
        while (!about.empty() && about.back() == '\n') about.pop_back();
        if (about.starts_with("compiler: ")) about.erase(0, 10);
        panels_.open_page("PGO: " + p.target, pgo_markdown(pgo_times(times), p, about));
        if (status) status_.notify("PGO stopped (status " + std::to_string(status) + "): its terminal says where", 1);
    });
}

}  // namespace blit

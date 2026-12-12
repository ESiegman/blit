// "Build with profile-guided optimization (PGO, BOLT)" (pgo.hpp): the run
// configuration's program, if a CMake build makes it, built as it is,
// instrumented, trained on the configuration's arguments, built with the
// profile (and laid out by BOLT where it can be), each timed; a page
// compares them.
#include "app.hpp"
#include "fsio.hpp"
#include "pgo.hpp"

namespace blit {

void App::pgo_run() {
    const BuildTask* rc = run_config();
    if (!rc || rc->program.empty()) return notify("PGO trains on the run configuration's program: .blit/run.json has none (\"Edit the run configurations\")", 1);
    const std::string program = rc->program;
    if (is_remote(program) || is_remote(build_root())) return notify("PGO: a project on this machine, for now", 1);
    // The CMake build folder that makes it: the nearest above it with a CMakeCache.txt.
    std::string dir = program.substr(0, program.rfind('/'));
    std::string cache;
    while (!dir.empty() && dir != "/" && !fs_read(dir + "/CMakeCache.txt", &cache, 4u << 20)) dir = dir.substr(0, dir.rfind('/'));
    if (cache.empty()) return notify(program + " is not made by a CMake build (no CMakeCache.txt above it): PGO here builds CMake projects", 1);
    PgoPlan p;
    p.source = cmake_cache_get(cache, "CMAKE_HOME_DIRECTORY");
    if (p.source.empty()) return notify(dir + "/CMakeCache.txt names no source folder", 1);
    p.out = p.source + "/build-pgo";
    p.program = program.substr(dir.size() + 1);
    p.args = rc->args;
    p.cwd = rc->cwd.empty() ? std::string() : (rc->cwd.starts_with("/") ? rc->cwd : build_root() + "/" + rc->cwd);
    p.cxx = cmake_cache_get(cache, "CMAKE_CXX_COMPILER");
    p.cc = cmake_cache_get(cache, "CMAKE_C_COMPILER");
    p.generator = cmake_cache_get(cache, "CMAKE_GENERATOR");
    p.target = program.substr(program.rfind('/') + 1);
    p.bolt = true;
    const std::string script = cache_dir() + "/pgo.sh";
    std::string why;
    (void)fs_mkdirs(cache_dir(), &why);  // (what is made in it says if this failed)
    if (!fs_write(script, pgo_script(p), &why)) return notify("Cannot write " + script + ": " + why, 1);
    const u64 term = build_command(p.source, "sh " + sh_word(script), "PGO: " + p.target);
    ended_then_[term] = [this, p](int status) {
        std::string times, about;
        fs_read(p.out + "/times.txt", &times, 1u << 20);
        fs_read(p.out + "/about.txt", &about, 4096);
        while (!about.empty() && about.back() == '\n') about.pop_back();
        if (about.starts_with("compiler: ")) about.erase(0, 10);
        docs_open("PGO: " + p.target, pgo_markdown(pgo_times(times), p, about));
        if (status) notify("PGO stopped (status " + std::to_string(status) + "): its terminal says where", 1);
    };
}

}  // namespace blit

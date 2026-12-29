// What threads that nobody waits for use as blit ends: a machine's figures
// (sample.hpp), a project's environment (projenv.hpp), which folders are
// trusted (trust.hpp, git.hpp), what was asked of the network (netlog.hpp)
// and who hears a notification's click (notify.hpp). exit() destroys the
// program's globals while such a thread may be at them (blit crashed so as
// it quit: "Show the machine", then the end of the run), so these are never
// destroyed. Each is used here, the globals destroyed as exit() does it,
// and used again, in a run of its own with freed memory overwritten.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>

#include <unistd.h>

#include "git.hpp"
#include "netlog.hpp"
#include "notify.hpp"
#include "remote.hpp"
#include "process.hpp"
#include "projenv.hpp"
#include "sample.hpp"
#include "scratch.hpp"
#include "trust.hpp"

using namespace blit;

extern "C" {
void __cxa_finalize(void*);
#if defined(__APPLE__)
// (macapp.m's, which a test has no app for.)
int blit_mac_notify_for(const char*, const char*, unsigned long long) { return 0; }
#endif
}

namespace {

struct Case {
    const char* name;
    void (*use)(const std::string& dir);
};

void machine(const std::string&) {
    MachineSample s;
    std::string why;
    if (!machine_sample(5, &s, &why)) std::printf("no figures: %s\n", why.c_str());
}

void environment(const std::string& dir) {
    project_env_notify([dir] { (void)dir.size(); });
    for (int i = 0; i < 500 && !project_env(dir, 60'000).ready; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    project_env_forget(dir);
    (void)project_env(dir, 0);
}

void trusted(const std::string& dir) {
    folder_trust_later(dir);
    folder_trust_later(dir + "/another of them, its name too long to be kept in place");
}

void held_back(const std::string& dir) {
    if (git_held_back(dir)) std::printf("held back\n");
    git_trust_check([dir, more = dir + "/more"](const std::string& root) { return root == more; });
}

void network(const std::string& dir) {
    net_log("the test's request, its name too long to be kept in place", "https://example.invalid/" + dir);
    net_log_file(dir + "/network.log");
}

void click(const std::string& dir) {
    system_notify_on_click([dir, more = dir + "/more"](u64) { (void)more.size(); });
}

constexpr Case kCases[] = {{"machine", machine}, {"environment", environment}, {"trusted", trusted}, {"held back", held_back}, {"network", network}, {"click", click}};

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3) {
        for (const Case& c : kCases) {
            if (std::string_view(argv[1]) != c.name) continue;
            c.use(argv[2]);
            __cxa_finalize(nullptr);  // (exit()'s: every global's destructor)
            c.use(argv[2]);
            std::_Exit(0);
        }
        std::_Exit(3);
    }
    std::string dir = scratch_name("exitglobals-XXXXXX");
    if (!::mkdtemp(dir.data())) return std::printf("FAIL: no folder\n"), 1;
    // (Freed memory overwritten, here and in the runs' own allocator: used after, it is no address.)
    ::setenv("MallocScribble", "1", 1);
    ::setenv("MALLOC_PERTURB_", "85", 1);
    int failed = 0;
    for (const Case& c : kCases) {
        ProcessSpec run;
        run.argv = {program_path(), c.name, dir};
        std::string said;
        const int code = process_run(run, &said, 60'000);
        if (code == 0) continue;
        std::printf("FAIL: %s: used once the globals are destroyed (exit %d)\n%s\n", c.name, code, said.c_str());
        ++failed;
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    if (!failed) std::printf("exitglobals: ok\n");
    return failed ? 1 : 0;
}

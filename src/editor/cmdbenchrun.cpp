// blit --bench-commands: the commands run and timed (cmdbench.hpp), in a
// process of its own, so that nothing blit does meanwhile is on its thread.
#include <cstdio>

#include "cmdbench.hpp"

#if !defined(_WIN32)
#include <sys/resource.h>

#include "process.hpp"
#endif

namespace blit {

#if defined(_WIN32)
int cmdbench_main(int, char**) {
    std::printf("Commands are not timed on Windows\n");
    return 1;
}
#else

namespace {

constexpr u64 kSayEvery = 250'000'000;  // (ns: said more often, the terminal's drawing would be in the times)
constexpr int kShellRuns = 10;

double cpu_seconds(const timeval& t) { return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_usec) * 1e-6; }

struct OneRun {
    double seconds = 0, user = 0, system = 0;
};

// A command run once. Its output goes nowhere; what it says of an error is
// shown where `errors` (each command's first run).
bool run_once(const std::string& command, bool errors, OneRun* r) {
    ProcessSpec spec;
    spec.argv = {"/bin/sh", "-c", command};
    spec.out = Stdio::kNull;
    spec.err = errors ? Stdio::kInherit : Stdio::kNull;
    rusage before{}, after{};
    ::getrusage(RUSAGE_CHILDREN, &before);
    Process p;
    std::string why;
    const u64 from = now_ns();
    if (!process_start(spec, &p, &why)) return std::printf("Could not start sh: %s\n", why.c_str()), false;
    const int status = process_wait(p.pid);
    r->seconds = static_cast<double>(now_ns() - from) * 1e-9;
    ::getrusage(RUSAGE_CHILDREN, &after);
    r->user = cpu_seconds(after.ru_utime) - cpu_seconds(before.ru_utime);
    r->system = cpu_seconds(after.ru_stime) - cpu_seconds(before.ru_stime);
    if (status != 0) std::printf("It ended with exit status %d, so it was not timed: %s\n(Where that is no failure, add \"|| true\" to it.)\n", status, command.c_str());
    return status == 0;
}

}  // namespace

int cmdbench_main(int argc, char** argv) {
    CmdBenchPlan plan;
    std::string why;
    if (!cmdbench_args(std::vector<std::string>(argv + 2, argv + argc), &plan, &why)) {
        std::printf("%s\nusage: blit --bench-commands [--warmup N] [--runs N] [--seconds S] [--export-json FILE] -- COMMAND...\n", why.c_str());
        return 1;
    }
    const size_t n = plan.commands.size();
    CmdBench b;
    b.warmup = static_cast<i32>(plan.warmup);
    std::vector<double> nothing;
    for (int i = 0; i < kShellRuns; ++i) {
        OneRun r;
        if (!run_once(":", false, &r)) return 1;
        nothing.push_back(r.seconds);
    }
    b.shell = cmdbench_stats(nothing).median;

    std::vector<u32> done(n), wanted(n, plan.runs);
    std::vector<OneRun> cpu(n);
    for (const std::string& c : plan.commands) b.commands.push_back({c, {}, -1, -1});
    for (size_t i = 0; i < n && plan.warmup; ++i) {
        std::printf("Warming up: %s\n", plan.commands[i].c_str());
        std::fflush(stdout);
        std::vector<double> took;
        for (u32 k = 0; k < plan.warmup; ++k) {
            OneRun r;
            if (!run_once(plan.commands[i], k == 0, &r)) return 1;
            took.push_back(r.seconds);
        }
        wanted[i] = cmdbench_runs(plan, cmdbench_stats(took).median);
    }
    u64 said = 0;
    for (int at = cmdbench_next(done, wanted); at >= 0; at = cmdbench_next(done, wanted)) {
        const size_t i = static_cast<size_t>(at);
        OneRun r;
        if (!run_once(plan.commands[i], plan.warmup == 0 && done[i] == 0, &r)) return 1;
        b.commands[i].times.push_back(r.seconds);
        cpu[i].user += r.user, cpu[i].system += r.system;
        if (++done[i] == 1 && plan.warmup == 0) wanted[i] = cmdbench_runs(plan, r.seconds);  // (nothing said before how long it takes)
        u32 runs = 0, all = 0;
        for (size_t k = 0; k < n; ++k) runs += done[k], all += wanted[k];
        if (const u64 now = now_ns(); now - said >= kSayEvery || runs == all) {
            said = now;
            std::printf("[%u/%u] %s: %s\n", runs, all, cmdbench_time(r.seconds).c_str(), plan.commands[i].c_str());
            std::fflush(stdout);
        }
    }
    for (size_t i = 0; i < n; ++i) b.commands[i].user = cpu[i].user / done[i], b.commands[i].system = cpu[i].system / done[i];
    std::printf("\n%s", cmdbench_table(b).c_str());
    if (plan.out.empty()) return 0;
    const std::string text = cmdbench_json(b);
    std::FILE* f = std::fopen(plan.out.c_str(), "wb");
    const bool wrote = f && std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if ((f && std::fclose(f) != 0) || !wrote) return std::printf("Could not write %s\n", plan.out.c_str()), 1;
    return 0;
}

#endif

}  // namespace blit

// OpenMP's parallel regions in a CPU profile (openmp.hpp): profiles built
// as perf's reader builds them, frame by frame, shaped as libgomp's and
// libomp's threads' stacks are (perf record -g on GCC 14 and Clang 19
// -fopenmp programs: a worker's region under gomp_thread_start, the
// barrier that ends it after its function returned, the master's under
// GOMP_parallel).
#include <cstdio>
#include <string>
#include <vector>

#include "openmp.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

using F = Profile::Frame;

static F fr(const char* name, const char* module, const char* file = "", u32 line = 0) {
    F f;
    f.name = name, f.module = module, f.file = file, f.line = line;
    return f;
}

int main() {
    const char* prog = "/home/u/omp/sum";
    const char* gomp = "/usr/lib/x86_64-linux-gnu/libgomp.so.1.0.0";
    const char* libc = "/usr/lib/x86_64-linux-gnu/libc.so.6";
    {
        // GCC: main's region main._omp_fn.0 on 4 threads, thread 4 given
        // three times the others' share; the others spin at the barrier
        // inside the region (GOMP_barrier) and after it.
        Profile p;
        p.program = prog;
        p.backend = "perf";
        p.unit = "ns";
        const F f_main = fr("main", prog, "sum.c", 10), f_start = fr("__libc_start_main", libc), f_par = fr("GOMP_parallel", gomp), f_fn = fr("main._omp_fn.0", prog, "sum.c", 14),
                f_work = fr("add_row", prog, "sum.c", 4), f_bar = fr("GOMP_barrier", gomp), f_bwait = fr("gomp_team_barrier_wait_end", gomp),
                f_futex = fr("futex_wait", "[kernel.kallsyms]"), f_tstart = fr("gomp_thread_start", gomp), f_clone = fr("clone3", libc);
        double t = 0;
        auto add = [&](std::vector<F> frames, u64 thread) { p.add(frames, 1'000'000, thread, "sum", t += 0.001); };
        for (int i = 0; i < 5; ++i) add({f_work, f_main, f_start}, 100);  // (serial, before)
        for (int round = 0; round < 3; ++round) {
            add({f_work, f_fn, f_par, f_main, f_start}, 100);
            add({f_work, f_fn, f_tstart, f_clone}, 101);
            add({f_work, f_fn, f_tstart, f_clone}, 102);
            for (int k = 0; k < 3; ++k) add({f_work, f_fn, f_tstart, f_clone}, 103);
            add({f_bwait, f_bar, f_fn, f_par, f_main, f_start}, 100);  // (in the region's barrier)
            add({f_futex, f_bwait, f_tstart, f_clone}, 101);           // (after the function returned)
            add({f_bwait, f_tstart, f_clone}, 102);
        }
        add({f_bwait, f_tstart, f_clone}, 104);  // (a thread in the pool, never in a region: before it)
        p.finish();
        const OmpReport r = openmp_report(p);
        check("the runtime", r.runtime, "libgomp");
        check("summary", openmp_summary(r), "1 OpenMP region on 5 threads; main._omp_fn.0 50% imbalanced, 33% waiting");
        check("text", openmp_text(r, p),
              "sum: OpenMP (libgomp), 5 threads, 1 parallel region (perf)\n\n"
              "Region                            time       work       waiting        imbalance  threads\n"
              "main._omp_fn.0                    27.0 ms    18.0 ms    9.0 ms 33%     50%        4  sum.c:14\n\n"
              "Outside the regions: 5.0 ms (15% of the profile), the serial part; 1.0 ms in the runtime before a thread's first region\n\n"
              "main._omp_fn.0: each thread's work (\xE2\x96\x88) and waiting (\xE2\x96\x91)\n"
              "  100 sum                \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91                3.0 ms + 3.0 ms\n"
              "  101 sum                \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91                3.0 ms + 3.0 ms\n"
              "  102 sum                \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91\xE2\x96\x91                3.0 ms + 3.0 ms\n"
              "  103 sum                \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88  9.0 ms + 0\n"
              "\nWork: samples in the region's own code and what it called. Waiting: samples in the OpenMP runtime, spinning at a barrier\n"
              "or a lock, or its own work, counted to the region the thread was last in. A CPU profile sees a thread only while it\n"
              "runs: one asleep at a barrier (OMP_WAIT_POLICY=passive, or once its spin has run out) is not counted. Imbalance:\n"
              "(most - mean) / most of the threads' work; 0% is an even share.\n");
    }
    {
        // Clang and LLVM's libomp: a region's function .omp_outlined.
        // under __kmp_invoke_microtask, the workers' waiting in
        // __kmp_fork_barrier's spin (kmp_flag_64 wait) under the pool's
        // __kmp_launch_worker; two regions, the second's work even.
        Profile p;
        p.program = prog;
        p.unit = "ns";
        const char* omp = "/usr/lib/llvm-19/lib/libomp.so.5";
        const F f_main = fr("main", prog), f_fork = fr("__kmpc_fork_call", omp), f_inv = fr("__kmp_invoke_microtask", omp), f_a = fr(".omp_outlined.", prog, "a.c", 8),
                f_b = fr(".omp_outlined..1", prog, "a.c", 20), f_wait = fr("kmp_flag_64<false, true>::wait", omp), f_fb = fr("__kmp_fork_barrier", omp),
                f_launch = fr("__kmp_launch_worker", omp), f_sy = fr("sched_yield", "[kernel.kallsyms]");
        double t = 0;
        auto add = [&](std::vector<F> frames, u64 thread) { p.add(frames, 1000, thread, "a", t += 0.001); };
        add({f_a, f_inv, f_fork, f_main}, 1);
        add({f_a, f_inv, f_fork, f_main}, 1);
        add({f_a, f_inv, f_launch}, 2);
        add({f_sy, f_wait, f_fb, f_launch}, 2);  // (done: at the next fork's barrier, counted to a)
        for (int k = 0; k < 4; ++k) add({f_b, f_inv, f_fork, f_main}, 1), add({f_b, f_inv, f_launch}, 2);
        p.finish();
        const OmpReport r = openmp_report(p);
        check("libomp: the runtime", r.runtime, "libomp");
        check("libomp: summary, the heaviest region first", openmp_summary(r), "2 OpenMP regions on 2 threads; .omp_outlined..1 0% imbalanced, 0% waiting");
        check("libomp: the other region's waiting", std::to_string(r.regions[1].wait) + " " + std::to_string(r.regions[1].work), "1000 3000");
    }
    {
        Profile p;
        p.program = prog;
        p.unit = "ns";
        p.add(std::vector<F>{fr("main", prog)}, 1000, 1, "a", 0.001);
        p.finish();
        check("none", openmp_summary(openmp_report(p)), "No OpenMP in this profile");
    }
    std::printf(failed ? "openmp: %d failed\n" : "openmp: all passed\n", failed);
    return failed ? 1 : 0;
}

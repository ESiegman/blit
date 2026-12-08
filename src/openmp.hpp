// OpenMP in a CPU profile: its parallel regions (the functions the compiler
// outlined for each: GCC's main._omp_fn.0, Clang's .omp_outlined.), each
// thread's work in each and its time in the OpenMP runtime (libgomp's,
// LLVM's libomp, Intel's libiomp5: spinning at a barrier, or the runtime's
// own work), and how evenly the work was shared.
#pragma once

#include <string>
#include <vector>

#include "common.hpp"
#include "profile.hpp"

namespace blit {

struct OmpThread {
    u64 id = 0;
    std::string name;
    u64 work = 0, wait = 0;  // the samples' weight: in the region's code, and in the runtime for it
};

struct OmpRegion {
    std::string name;  // the outlined function ("main._omp_fn.0")
    std::string file;  // where it is (its first line with samples)
    u32 line = 0;
    u64 work = 0, wait = 0;
    std::vector<OmpThread> threads;  // those that took part, by number
    // How unevenly the work was shared: (most - mean) / most of the
    // threads' work, 0 even, near 1 one thread did it all.
    double imbalance() const;
};

struct OmpReport {
    std::string runtime;  // "libgomp", "libomp", "libiomp5"; empty: no OpenMP in the profile
    std::vector<OmpRegion> regions;  // the heaviest first
    std::vector<OmpThread> threads;  // every thread: its work in regions, its time in the runtime
    u64 serial = 0;     // weight outside every region and the runtime (the program's serial part, and its other threads')
    u64 pool_wait = 0;  // in the runtime before any region on that thread (starting the threads)
    u64 total = 0;
};

// From a profile's samples, in the order they came (its timeline): a
// sample in the runtime with a region's function above it is that
// region's wait; one without (a worker at the barrier that ends a region,
// after its function has returned) is the last region that thread was in.
OmpReport openmp_report(const Profile& p);

// As text, for a tab: the regions, then each one's threads as bars.
std::string openmp_text(const OmpReport& r, const Profile& p);
// One line: "3 OpenMP regions on 16 threads; main._omp_fn.0 31% imbalanced, 22% waiting"
std::string openmp_summary(const OmpReport& r);

}  // namespace blit

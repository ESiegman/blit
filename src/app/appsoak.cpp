// What a soak test measures of blit, and the leaks it plants (appsoak.hpp).
#include "appsoak.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#if defined(__APPLE__)
#include <mach/mach.h>
#include <malloc/malloc.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

#include "appdiag.hpp"

#if defined(__SANITIZE_ADDRESS__)
extern "C" size_t __sanitizer_get_current_allocated_bytes();
#endif

namespace blit {

namespace {

long g_frame_us = 0;              // (planted: each frame this much longer)
void* volatile g_kept = nullptr;  // (planted: the last block leaked, so that the compiler keeps the allocation)

// Allocated and not freed, by the allocator's own count. (Not the memory
// resident, which also moves as the allocator keeps or returns pages: a
// leak of a few KB a round shows here long before it does there.)
u64 heap_bytes() {
#if defined(__SANITIZE_ADDRESS__)
    return __sanitizer_get_current_allocated_bytes();  // (malloc is the sanitizer's)
#elif defined(__APPLE__)
    malloc_statistics_t s{};
    ::malloc_zone_statistics(nullptr, &s);  // (every zone's)
    return s.size_in_use;
#elif defined(__GLIBC__)
    const struct mallinfo2 m = ::mallinfo2();
    return m.uordblks + m.hblkhd;
#else
    return 0;
#endif
}

// A folder's entries that are numbers.
u64 numbers_in(const char* folder) {
    DIR* const d = ::opendir(folder);
    if (!d) return 0;
    u64 n = 0;
    while (const dirent* const e = ::readdir(d)) n += e->d_name[0] >= '0' && e->d_name[0] <= '9';
    ::closedir(d);
    return n;
}

u64 open_files() {
    const u64 n = numbers_in("/dev/fd");
    return n ? n - 1 : 0;  // (without the one that reads the folder)
}

u64 threads_now() {
#if defined(__APPLE__)
    thread_act_array_t list = nullptr;
    mach_msg_type_number_t n = 0;
    if (::task_threads(mach_task_self(), &list, &n) != KERN_SUCCESS) return 0;
    for (mach_msg_type_number_t i = 0; i < n; ++i) ::mach_port_deallocate(mach_task_self(), list[i]);
    ::vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(list), n * sizeof *list);
    return n;
#else
    return numbers_in("/proc/self/task");
#endif
}

double thread_cpu_us() {
    timespec t{};
    ::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) * 1e6 + static_cast<double>(t.tv_nsec) * 1e-3;
}

}  // namespace

std::string soak_usage(const std::function<void()>& draw, int frames) {
    // (The memory first: what drawing leaves is the next round's.)
    const u64 heap = heap_bytes(), own = own_memory_bytes(), resident = resident_bytes(), files = open_files(), threads = threads_now();
    std::vector<double> took;
    for (int i = 0; i < frames; ++i) {
        const double t0 = thread_cpu_us();
        draw();
        const double drawn = thread_cpu_us();
        while (g_frame_us > 0 && thread_cpu_us() - drawn < static_cast<double>(g_frame_us)) {}
        took.push_back(thread_cpu_us() - t0);
    }
    double median = 0;
    if (!took.empty()) {
        const auto mid = took.begin() + static_cast<std::ptrdiff_t>(took.size() / 2);
        std::nth_element(took.begin(), mid, took.end());
        median = *mid;
    }
    char b[256];
    std::snprintf(b, sizeof b, "usage heap %llu own %llu resident %llu files %llu threads %llu frame %.1f", static_cast<unsigned long long>(heap), static_cast<unsigned long long>(own),
                  static_cast<unsigned long long>(resident), static_cast<unsigned long long>(files), static_cast<unsigned long long>(threads), median);
    return b;
}

bool soak_plant(const std::string& what) {
    const size_t sp = what.find(' ');
    const std::string kind = what.substr(0, sp);
    const long n = sp == std::string::npos ? 1 : std::atol(what.c_str() + sp + 1);
    if (kind == "heap") {
        void* const p = std::malloc(static_cast<size_t>(n));
        if (p) std::memset(p, 1, static_cast<size_t>(n));  // (touched: resident as well)
        g_kept = p;
    } else if (kind == "files") {
        for (long i = 0; i < n; ++i)
            if (::open("/dev/null", O_RDONLY | O_CLOEXEC) < 0) return false;
    } else if (kind == "threads") {
        for (long i = 0; i < n; ++i) {
            pthread_t t{};
            const auto forever = [](void*) -> void* {
                for (;;) ::pause();
            };
            if (::pthread_create(&t, nullptr, forever, nullptr) != 0) return false;
            ::pthread_detach(t);
        }
    } else if (kind == "frames") {
        g_frame_us += n;
    } else {
        return false;
    }
    return true;
}

}  // namespace blit

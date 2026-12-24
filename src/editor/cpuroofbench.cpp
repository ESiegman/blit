// The program that measures a machine's ceilings for a roofline
// (cpuroof.hpp): C, compiled there by its own compiler for its own CPU, so
// that it knows no CPU by name. How fast it computes with whole vectors and
// one number at a time, and how fast it reads from each cache and from
// memory, with as many threads as it is told.
#include "cpuroof.hpp"

namespace blit {

std::string_view roof_bench_source() {
    static constexpr std::string_view kSource = R"ROOF(#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { kChain = 16, kElements = 1024, kMostCpus = 4096 };

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec;
}

// Each element through a chain of multiply-adds: no element waits for another.
#define PEAK(NAME, T)                                                              \
    __attribute__((noinline)) void NAME(T* restrict x, T b, T c, long times) {     \
        for (long t = 0; t < times; ++t) {                                         \
            for (int i = 0; i < kElements; ++i) {                                  \
                T v = x[i];                                                        \
                v = v * b + c, v = v * b + c, v = v * b + c, v = v * b + c;        \
                v = v * b + c, v = v * b + c, v = v * b + c, v = v * b + c;        \
                v = v * b + c, v = v * b + c, v = v * b + c, v = v * b + c;        \
                v = v * b + c, v = v * b + c, v = v * b + c, v = v * b + c;        \
                x[i] = v;                                                          \
            }                                                                      \
            __asm__ volatile("" : : "r"(x) : "memory");                            \
        }                                                                          \
    }
#ifdef ONE_AT_A_TIME
PEAK(dp_scalar, double)
PEAK(sp_scalar, float)
#else
PEAK(dp_vector, double)
PEAK(sp_vector, float)
void dp_scalar(double* restrict x, double b, double c, long times);
void sp_scalar(float* restrict x, float b, float c, long times);

// Four places of an array read at once, so that no sum is waited for.
__attribute__((noinline)) static unsigned long long read_all(const unsigned long long* a, long quarter) {
    unsigned long long p = 0, q = 0, r = 0, s = 0;
    for (long i = 0; i < quarter; ++i) p |= a[i], q |= a[i + quarter], r |= a[i + 2 * quarter], s |= a[i + 3 * quarter];
    return p | q | r | s;
}

static long file_number(const char* path) {
    char text[64] = {0};
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    const int got = fgets(text, sizeof text, f) != NULL;
    fclose(f);
    char* end = text;
    const long n = got ? strtol(text, &end, 10) : 0;
    return *end == 'K' ? n << 10 : *end == 'M' ? n << 20 : n;
}
// How many CPUs a list ("0-7,64-71") has of those in `mine`; *first the first of them.
static int in_list(const char* path, const char* mine, int* first) {
    char text[4096] = {0};
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    const int got = fgets(text, sizeof text, f) != NULL;
    fclose(f);
    int n = 0;
    *first = -1;
    for (char* p = text; got && *p >= '0' && *p <= '9';) {
        const long a = strtol(p, &p, 10);
        const long b = *p == '-' ? strtol(p + 1, &p, 10) : a;
        for (long c = a; c <= b && c < kMostCpus; ++c)
            if (mine[c]) {
                if (*first < 0) *first = (int)c;
                ++n;
            }
        if (*p == ',') ++p;
    }
    return n;
}

typedef struct {
    int cpu;
    long bytes;  // of the array it reads (0: it computes)
    int kind;    // 0 to 3: double and float, whole vectors and one at a time
    double rate;
} Work;
static pthread_barrier_t together;

static void* work(void* given) {
    Work* w = given;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(w->cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    const size_t room = w->bytes ? (size_t)w->bytes : kElements * sizeof(double);
    void* memory = NULL;
    if (posix_memalign(&memory, 4096, room)) memory = NULL;
    if (memory) memset(memory, 0, room);  // (its own thread's: on the memory near it)
    for (int round = 0; round < 3; ++round) {
        pthread_barrier_wait(&together);
        if (!memory) continue;
        double done = 0;
        const double from = now();
        double to = from;
        for (long times = 1; to - from < 0.04;) {
            const double at = to;
            if (w->bytes) {
                for (long t = 0; t < times; ++t) {
                    const unsigned long long seen = read_all(memory, w->bytes / 32);
                    __asm__ volatile("" : : "r"(seen), "r"(memory) : "memory");
                }
                done += (double)times * (double)(w->bytes / 32 * 32);
            } else {
                if (w->kind == 0) dp_vector(memory, 0.999, 0.001, times);
                if (w->kind == 1) sp_vector(memory, 0.999f, 0.001f, times);
                if (w->kind == 2) dp_scalar(memory, 0.999, 0.001, times);
                if (w->kind == 3) sp_scalar(memory, 0.999f, 0.001f, times);
                done += (double)times * kElements * kChain * 2;
            }
            to = now();
            if (to - at < 0.004) times *= 2;
        }
        if (done / (to - from) > w->rate) w->rate = done / (to - from);
    }
    free(memory);
    return NULL;
}

static double all_of(const int* cpus, int threads, long bytes, int kind) {
    Work* w = calloc((size_t)threads, sizeof *w);
    pthread_t* t = calloc((size_t)threads, sizeof *t);
    double sum = 0;
    int made = 0;
    pthread_barrier_init(&together, NULL, (unsigned)threads);
    for (int i = 0; i < threads; ++i) {
        w[i] = (Work){cpus[i], bytes, kind, 0};
        if (pthread_create(&t[i], NULL, work, &w[i])) exit(1);
        ++made;
    }
    for (int i = 0; i < made; ++i) pthread_join(t[i], NULL), sum += w[i].rate;
    free(w), free(t);
    return sum;
}

int main(int argc, char** argv) {
    static char mine[kMostCpus];
    static int cpus[kMostCpus];
    cpu_set_t set;
    int cores = 0;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof set, &set)) {
        CPU_ZERO(&set);
        CPU_SET(0, &set);
    }
    for (int c = 0; c < kMostCpus && c < CPU_SETSIZE; ++c) mine[c] = CPU_ISSET(c, &set) != 0;
    for (int c = 0; c < kMostCpus; ++c) {  // (one thread of each core)
        char path[128];
        int first = -1;
        if (!mine[c]) continue;
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", c);
        if (!in_list(path, mine, &first) || first == c) cpus[cores++] = c;
    }
    int threads = argc > 1 ? atoi(argv[1]) : 1;
    if (threads < 1 || threads > cores) threads = cores;
    long size[4] = {0}, last = 0;
    int shared[4] = {1, 1, 1, 1};
    for (int i = 0; i < 8; ++i) {
        char path[128], type[32] = {0};
        const char* at = "/sys/devices/system/cpu/cpu%d/cache/index%d/%s";
        snprintf(path, sizeof path, at, cpus[0], i, "type");
        FILE* f = fopen(path, "r");
        if (!f) break;
        const int got = fgets(type, sizeof type, f) != NULL;
        fclose(f);
        if (!got || type[0] == 'I') continue;
        snprintf(path, sizeof path, at, cpus[0], i, "level");
        const long level = file_number(path);
        if (level < 1 || level > 3) continue;
        snprintf(path, sizeof path, at, cpus[0], i, "size");
        size[level] = file_number(path);
        // (Those of the threads that run here and share it.)
        static char used[kMostCpus];
        int first = -1;
        memset(used, 0, sizeof used);
        for (int k = 0; k < threads; ++k) used[cpus[k]] = 1;
        snprintf(path, sizeof path, at, cpus[0], i, "shared_cpu_list");
        shared[level] = in_list(path, used, &first);
        if (shared[level] < 1) shared[level] = 1;
    }
    const long pages = sysconf(_SC_AVPHYS_PAGES), page = sysconf(_SC_PAGESIZE);
    const long most = pages / 4 / threads * page;  // (a quarter of the memory that is free, at most)
    printf("roof cores %d\nroof threads %d\n", cores, threads);
    static const char* const names[4] = {"dp vector", "sp vector", "dp scalar", "sp scalar"};
    for (int k = 0; k < 4; ++k) printf("roof peak %s %.6g\n", names[k], all_of(cpus, threads, 0, k)), fflush(stdout);
    for (int l = 1; l <= 3; ++l) {
        if (!size[l]) continue;
        last = size[l] / shared[l];
        const long half = most > 0 && last / 2 > most ? most : last / 2;
        printf("roof cache L%d %ld\nroof read L%d %.6g\n", l, size[l], l, all_of(cpus, threads, half & ~31L, 0)), fflush(stdout);
    }
    long bytes = last * 4 > 64L << 20 ? last * 4 : 64L << 20;
    if (most > 0 && bytes > most) bytes = most;
    printf("roof read DRAM %.6g\nroof done\n", all_of(cpus, threads, bytes & ~31L, 0));
    return 0;
}
#endif
)ROOF";
    return kSource;
}

}  // namespace blit

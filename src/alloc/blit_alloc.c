// blit's allocation sampler, put into a program it profiles
// (DYLD_INSERT_LIBRARIES on a Mac, LD_PRELOAD on Linux). malloc, calloc,
// realloc, the aligned ones and free go through here: allocations are
// sampled by bytes (on average one for each BLIT_ALLOC_RATE bytes, each
// weighing that much, a larger one always and weighing its size), each
// with its stack; a sampled block freed again is no longer held. When the
// program ends (or is stopped with SIGINT or SIGTERM) what was sampled is
// written to BLIT_ALLOC_OUT, each address named as dladdr knows it, for
// profile.cpp to read: what was allocated, and what was still held.
//
// With BLIT_ALLOC_PLACE_MS (Linux), which memory node each sampled block's
// pages are on is asked of the kernel too, that often in milliseconds and as
// the block is freed: where they landed, and each time they moved
// (memplace.cpp reads it).
// With BLIT_HEAP_DIR set every block is kept instead, for the live heap map
// (blit_heapmap.c).
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include "blit_heapmap.h"

// In a program built with AddressSanitizer, ThreadSanitizer or
// MemorySanitizer, or for libFuzzer, the sanitizer's allocator is the real
// one: nothing here takes malloc's names (glibc's own, under the
// sanitizer's, would hand out blocks it never sees), and the sampler's
// hooks, blit_alloc_malloc and the rest, call malloc and free. So too with
// BLIT_ALLOC_NO_INTERPOSE (tests/alloc_stress.c, which calls the hooks
// itself, with the sampler built into it).
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define BLIT_ALLOC_SANITIZED 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
#define BLIT_ALLOC_SANITIZED 1
#endif
#if defined(BLIT_ALLOC_SANITIZED) || defined(BLIT_ALLOC_NO_INTERPOSE)
#define BLIT_ALLOC_FALLBACK 1
#endif

// The real allocator.
#if defined(__APPLE__) || defined(BLIT_ALLOC_FALLBACK)
#if defined(__APPLE__)
#include <malloc/malloc.h>
#endif
#define REAL_MALLOC malloc
#define REAL_CALLOC calloc
#define REAL_REALLOC realloc
#define REAL_FREE free
#define REAL_MEMALIGN posix_memalign
#else
extern void* __libc_malloc(size_t);
extern void* __libc_calloc(size_t, size_t);
extern void* __libc_realloc(void*, size_t);
extern void __libc_free(void*);
extern void* __libc_memalign(size_t, size_t);
#define REAL_MALLOC __libc_malloc
#define REAL_CALLOC __libc_calloc
#define REAL_REALLOC __libc_realloc
#define REAL_FREE __libc_free
#endif

enum { kFrames = 48 };

typedef struct {
    void* ptr;
    size_t weight, size;
    int live, n;
    void* frames[kFrames];
} Sample;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static size_t g_rate = 65536;
static Sample* g_samples;  // (in memory of its own, from mmap: never through the allocator)
static size_t g_count, g_cap;
static atomic_ullong g_bytes, g_allocs;
static atomic_int g_ready, g_written;
static int g_map = -1;  // (whether the live heap map is kept; -1: not known yet. The sampler, then, only if it is to write too)
// Which blocks are sampled and still held: a table of their addresses
// (open addressing), and a filter of bits that a free looks at first.
static uintptr_t* g_live;
static size_t g_live_cap, g_live_n;
static _Atomic(uint64_t) g_filter[1 << 14];
static __thread long long t_until;  // bytes until the next sample
static __thread int t_busy;         // (inside the sampler: what it allocates itself is not sampled)
static __thread volatile sig_atomic_t t_held;    // (how many times over this thread has the lock, waits for it, or writes the profile)
static __thread volatile sig_atomic_t t_signal;  // (a signal that came meanwhile: taken once it has not)

static void on_signal(int sig);

static void hold(void) { ++t_held; }
static void release(void) {
    if (--t_held || !t_signal) return;
    const int sig = t_signal;
    t_signal = 0;
    on_signal(sig);
}
static void lock(void) {
    hold();
    pthread_mutex_lock(&g_lock);
}
static void unlock(void) {
    pthread_mutex_unlock(&g_lock);
    release();
}

// A child of fork has only the thread that forked, and the lock as another
// may have had it: taken before, it is the child's to begin anew. What the
// forking thread allocates or frees meanwhile is not looked at (blit_heapmap.c
// has why).
static void in_child(void) {
    static const pthread_mutex_t fresh = PTHREAD_MUTEX_INITIALIZER;
    memcpy(&g_lock, &fresh, sizeof g_lock);
    t_signal = 0;  // (one that came meanwhile was for the parent)
    --t_held;
}

static void* raw(size_t n) {
    void* p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

static uint64_t hash_of(uintptr_t p) {
    uint64_t h = (uint64_t)p * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 29);
}

// ---------------------------------------------------------------- where the pages are

// The kernel's answers: each page's node, or a negative errno (-ENOENT: not
// touched yet), and the node of the CPU this thread is on. (A test gives its
// own: tests/alloc_places.c.)
#if defined(BLIT_ALLOC_PLACES_TEST)
long blit_alloc_test_pages(unsigned long n, void** pages, int* status);
int blit_alloc_test_node(void);
#define PLACE_PAGES blit_alloc_test_pages
#define PLACE_NODE blit_alloc_test_node
#elif defined(__linux__)
static long place_pages(unsigned long n, void** pages, int* status) { return syscall(SYS_move_pages, 0, n, pages, NULL, status, 0); }
static int place_node(void) {
    unsigned cpu = 0, node = 0;
    return syscall(SYS_getcpu, &cpu, &node, NULL) == 0 ? (int)node : -1;
}
#define PLACE_PAGES place_pages
#define PLACE_NODE place_node
#endif

#if defined(PLACE_PAGES)
enum { kPages = 64, kBatch = 1024, kUntouched = -1, kUnread = -2 };

typedef struct {
    int ran;               // the node of the thread that allocated it (-1: not known)
    int n;                 // the pages looked at
    short first[kPages];   // the node each was first seen on
    short now[kPages];
} Place;
typedef struct {
    size_t sample;
    unsigned ms;
    short from, to;
    unsigned pages;
} Move;

static int g_place_ms;    // (0: not asked for)
static atomic_int g_place_err;  // the kernel's refusal
static Place* g_places;   // as g_samples
static Move* g_moves;
static size_t g_moves_n, g_moves_cap;
static size_t g_page = 4096;
static struct timespec g_began;

static unsigned place_time(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned)((t.tv_sec - g_began.tv_sec) * 1000 + (t.tv_nsec - g_began.tv_nsec) / 1000000);
}

static uintptr_t place_page(const Sample* s, int i, int n) {
    const uintptr_t lo = (uintptr_t)s->ptr & ~(uintptr_t)(g_page - 1), hi = ((uintptr_t)s->ptr + (s->size ? s->size - 1 : 0)) & ~(uintptr_t)(g_page - 1);
    const size_t pages = (hi - lo) / g_page + 1;  // (more than are looked at: evenly over them)
    return lo + (size_t)i * pages / (size_t)n * g_page;
}

static void place_moved(size_t sample, unsigned ms, short from, short to) {
    for (size_t i = g_moves_n; i-- > 0 && g_moves[i].sample == sample && g_moves[i].ms == ms;)
        if (g_moves[i].from == from && g_moves[i].to == to) return (void)++g_moves[i].pages;
    if (g_moves_n == g_moves_cap) {
        const size_t cap = g_moves_cap ? g_moves_cap * 2 : 4096;
        Move* m = raw(cap * sizeof(Move));
        if (!m) return;
        if (g_moves) memcpy(m, g_moves, g_moves_n * sizeof(Move)), munmap(g_moves, g_moves_cap * sizeof(Move));
        g_moves = m, g_moves_cap = cap;
    }
    g_moves[g_moves_n++] = (Move){sample, ms, from, to, 1};
}

// Some samples' pages asked about at once. (With the lock held: none of them is freed meanwhile.)
static void place_look(const size_t* samples, size_t n) {
    static void* pages[kBatch];
    static int status[kBatch];
    size_t k = 0;
    for (size_t i = 0; i < n; ++i)
        for (int j = 0; j < g_places[samples[i]].n; ++j) pages[k++] = (void*)place_page(&g_samples[samples[i]], j, g_places[samples[i]].n);
    if (!k) return;
    if (PLACE_PAGES(k, pages, status) < 0) {
        g_place_err = errno;
        return;
    }
    const unsigned ms = place_time();
    k = 0;
    for (size_t i = 0; i < n; ++i) {
        Place* p = &g_places[samples[i]];
        for (int j = 0; j < p->n; ++j, ++k) {
            if (status[k] < 0) {
                if (p->first[j] < 0) p->first[j] = status[k] == -ENOENT || status[k] == -EFAULT ? kUntouched : kUnread;  // (-EFAULT: the zero page)
                continue;  // (swapped out, or being moved: where it was)
            }
            const short at = (short)status[k];
            if (p->first[j] < 0) p->first[j] = at;
            else if (p->now[j] != at) place_moved(samples[i], ms, p->now[j], at);
            p->now[j] = at;
        }
    }
}

static void place_round(void) {
    size_t batch[kBatch / kPages];
    for (size_t at = 0;;) {
        size_t n = 0;
        lock();  // (let go between batches: the program's own threads wait for it)
        for (; at < g_count && n < kBatch / kPages; ++at)
            if (g_samples[at].live) batch[n++] = at;
        if (n) place_look(batch, n);
        const int more = at < g_count && !g_place_err;
        unlock();
        if (!more) return;
    }
}

static void* place_watch(void* arg) {
    (void)arg;
    t_busy = 1;
    while (!atomic_load(&g_written) && !g_place_err) {
        place_round();
        const struct timespec t = {g_place_ms / 1000, (long)(g_place_ms % 1000) * 1000000};
        nanosleep(&t, NULL);
    }
    return NULL;
}

static void place_start(void) {
    const char* ms = getenv("BLIT_ALLOC_PLACE_MS");
    if (!ms || atoi(ms) <= 0) return;
    g_place_ms = atoi(ms);
    g_page = (size_t)sysconf(_SC_PAGESIZE);
    clock_gettime(CLOCK_MONOTONIC, &g_began);
    sigset_t all, was;
    sigfillset(&all);  // (the program's signals are for its own threads)
    pthread_sigmask(SIG_SETMASK, &all, &was);
    pthread_t t;
    if (pthread_create(&t, NULL, place_watch, NULL) == 0) pthread_detach(t);
    pthread_sigmask(SIG_SETMASK, &was, NULL);
}

static void place_new(size_t index) {
    if (!g_places) return;
    Place* p = &g_places[index];
    const Sample* s = &g_samples[index];
    const uintptr_t lo = (uintptr_t)s->ptr & ~(uintptr_t)(g_page - 1), hi = ((uintptr_t)s->ptr + (s->size ? s->size - 1 : 0)) & ~(uintptr_t)(g_page - 1);
    const size_t pages = (hi - lo) / g_page + 1;
    p->ran = PLACE_NODE();
    p->n = pages > kPages ? kPages : (int)pages;
    for (int i = 0; i < p->n; ++i) p->first[i] = p->now[i] = kUntouched;
}

static void place_write(int fd, void (*put)(int, const char*, size_t)) {
    if (!g_place_ms) return;
    char line[1024];
    int k = snprintf(line, sizeof line, "place %zu %d %u %d\n", g_page, g_place_ms, place_time(), atomic_load(&g_place_err));
    put(fd, line, (size_t)k);
    for (size_t i = 0; i < g_count && g_places; ++i) {
        const Place* p = &g_places[i];
        int untouched = 0, unread = 0;
        for (int j = 0; j < p->n; ++j) untouched += p->first[j] == kUntouched, unread += p->first[j] == kUnread;
        k = snprintf(line, sizeof line, "n %zu %d %d %d %d", i, p->ran, p->n, untouched, unread);
        put(fd, line, (size_t)k);
        for (int j = 0; j < p->n; ++j) {
            int before = 0, same = 1;
            for (int o = 0; o < j; ++o) before += p->first[o] == p->first[j];
            if (before || p->first[j] < 0) continue;
            for (int o = j + 1; o < p->n; ++o) same += p->first[o] == p->first[j];
            k = snprintf(line, sizeof line, " %d:%d", p->first[j], same);
            put(fd, line, (size_t)k);
        }
        put(fd, "\n", 1);
    }
    for (size_t i = 0; i < g_moves_n; ++i) {
        k = snprintf(line, sizeof line, "m %zu %u %d %d %u\n", g_moves[i].sample, g_moves[i].ms, g_moves[i].from, g_moves[i].to, g_moves[i].pages);
        put(fd, line, (size_t)k);
    }
}
#endif

static void live_put(uintptr_t p, size_t index) {
    if (g_live_n * 2 >= g_live_cap) {
        const size_t cap = g_live_cap ? g_live_cap * 2 : 4096;
        uintptr_t* t = raw(cap * 2 * sizeof(uintptr_t));
        if (!t) return;
        for (size_t i = 0; i < g_live_cap; ++i)
            if (g_live[2 * i]) {
                size_t k = hash_of(g_live[2 * i]) & (cap - 1);
                while (t[2 * k]) k = (k + 1) & (cap - 1);
                t[2 * k] = g_live[2 * i], t[2 * k + 1] = g_live[2 * i + 1];
            }
        if (g_live) munmap(g_live, g_live_cap * 2 * sizeof(uintptr_t));
        g_live = t, g_live_cap = cap;
    }
    size_t k = hash_of(p) & (g_live_cap - 1);
    while (g_live[2 * k] && g_live[2 * k] != p) k = (k + 1) & (g_live_cap - 1);
    if (!g_live[2 * k])
        ++g_live_n;
    else
        g_samples[g_live[2 * k + 1]].live = 0;  // (freed where the sampler never saw it, and handed out again)
    g_live[2 * k] = p, g_live[2 * k + 1] = index;
    const uint64_t h = hash_of(p);
    atomic_fetch_or(&g_filter[(h >> 6) & ((1 << 14) - 1)], 1ull << (h & 63));
}

// A sampled block freed: no longer held. (Removed with backward shifting, so that the table needs no tombstones.)
static void live_take(uintptr_t p) {
    if (!g_live_cap) return;
    size_t k = hash_of(p) & (g_live_cap - 1);
    while (g_live[2 * k] && g_live[2 * k] != p) k = (k + 1) & (g_live_cap - 1);
    if (!g_live[2 * k]) return;
#if defined(PLACE_PAGES)
    if (g_places && !g_place_err) place_look(&g_live[2 * k + 1], 1);  // (the last that is seen of it)
#endif
    g_samples[g_live[2 * k + 1]].live = 0;
    g_live[2 * k] = 0;
    --g_live_n;
    for (size_t j = (k + 1) & (g_live_cap - 1); g_live[2 * j]; j = (j + 1) & (g_live_cap - 1)) {
        const size_t want = hash_of(g_live[2 * j]) & (g_live_cap - 1);
        if ((j > k && (want <= k || want > j)) || (j < k && want <= k && want > j)) {
            g_live[2 * k] = g_live[2 * j], g_live[2 * k + 1] = g_live[2 * j + 1];
            g_live[2 * j] = 0;
            k = j;
        }
    }
}

static void note(void* p, size_t size) {
    if (!p || t_busy || t_held || !atomic_load(&g_ready)) return;
    atomic_fetch_add(&g_bytes, size);
    atomic_fetch_add(&g_allocs, 1);
    if (t_until == 0) t_until = (long long)(g_rate / 2 + ((uintptr_t)&t_until >> 4) % g_rate);  // (first in the thread: somewhere in the first stretch)
    t_until -= (long long)size;
    if (t_until > 0) return;
    // Sampled: as many strides as it went past, at least its size.
    size_t weight = g_rate;
    while (t_until <= 0) t_until += (long long)g_rate, weight += g_rate;
    weight -= g_rate;
    if (weight < size) weight = size;
    t_busy = 1;
    void* frames[kFrames + 2];
    const int n = backtrace(frames, kFrames + 2);
    lock();
    if (g_count == g_cap) {
        const size_t cap = g_cap ? g_cap * 2 : 4096;
        Sample* s = raw(cap * sizeof(Sample));
        if (s) {
            if (g_samples) memcpy(s, g_samples, g_count * sizeof(Sample)), munmap(g_samples, g_cap * sizeof(Sample));
            g_samples = s;
#if defined(PLACE_PAGES)
            if (g_place_ms) {
                Place* q = raw(cap * sizeof(Place));
                if (q && g_places) memcpy(q, g_places, g_count * sizeof(Place));
                if (g_places) munmap(g_places, g_cap * sizeof(Place));
                g_places = q;
                if (!q) g_place_err = ENOMEM;
            }
#endif
            g_cap = cap;
        }
    }
    if (g_count < g_cap) {
        Sample* s = &g_samples[g_count];
        s->ptr = p, s->weight = weight, s->size = size, s->live = 1;
        s->n = n > 2 ? n - 2 : 0;  // (the sampler's own two frames left out)
        memcpy(s->frames, frames + 2, (size_t)s->n * sizeof(void*));
        live_put((uintptr_t)p, g_count);
#if defined(PLACE_PAGES)
        place_new(g_count);
#endif
        ++g_count;
    }
    unlock();
    t_busy = 0;
}

// A block handed out, to whichever of the two are kept.
static inline void noted(void* p, size_t size) {
    if (g_map) blit_heapmap_note(p, size);
    note(p, size);
}

static void forget(void* p) {
    if (g_map) blit_heapmap_forget(p);
    if (!p || t_held || !atomic_load(&g_ready)) return;
    const uint64_t h = hash_of((uintptr_t)p);
    if (!(atomic_load(&g_filter[(h >> 6) & ((1 << 14) - 1)]) & (1ull << (h & 63)))) return;  // (never sampled: the common case)
    lock();
    live_take((uintptr_t)p);
    unlock();
}

// ---------------------------------------------------------------- written out

static void put(int fd, const char* s, size_t n) {
    while (n) {
        const ssize_t k = write(fd, s, n);
        if (k <= 0) {
            if (k < 0 && errno == EINTR) continue;
            return;
        }
        s += k, n -= (size_t)k;
    }
}

#define HOOK __attribute__((visibility("hidden")))
HOOK void blit_alloc_write_out(void);
static void write_profile(void) {
    const char* path = getenv("BLIT_ALLOC_OUT");
    if (!path || !*path) return;
    t_busy = 1;
#if defined(PLACE_PAGES)
    if (g_place_ms && !g_place_err) place_round();
#endif
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return;
    char line[1024];
    int k = snprintf(line, sizeof line, "blit-alloc 1\nrate %zu\ntotal %llu %llu\n", g_rate, (unsigned long long)atomic_load(&g_bytes), (unsigned long long)atomic_load(&g_allocs));
    put(fd, line, (size_t)k);
    lock();
    // Each address once: where it is (its image and that image's base), and its symbol if dladdr has one.
    Dl_info self;
    const int have_self = dladdr((void*)&blit_alloc_write_out, &self);
    for (size_t i = 0; i < g_count; ++i) {
        const Sample* s = &g_samples[i];
        k = snprintf(line, sizeof line, "s %zu %zu %d", s->weight, s->size, s->live);
        put(fd, line, (size_t)k);
        for (int f = 0; f < s->n; ++f) {
            Dl_info info;
            if (dladdr(s->frames[f], &info) && have_self && info.dli_fbase == self.dli_fbase) continue;  // (the sampler's own)
            k = snprintf(line, sizeof line, " %llx", (unsigned long long)(uintptr_t)s->frames[f]);
            put(fd, line, (size_t)k);
        }
        put(fd, "\n", 1);
    }
    // The images the addresses are in, each address once.
    size_t frames = 0;
    for (size_t i = 0; i < g_count; ++i) frames += (size_t)g_samples[i].n;
    size_t cap = 64;
    while (cap < frames * 2) cap *= 2;
    uintptr_t* seen = raw(cap * sizeof(uintptr_t));
    for (size_t i = 0; i < g_count && seen; ++i)
        for (int f = 0; f < g_samples[i].n; ++f) {
            const uintptr_t at = (uintptr_t)g_samples[i].frames[f];
            size_t h = hash_of(at) & (cap - 1);
            while (seen[h] && seen[h] != at) h = (h + 1) & (cap - 1);
            if (seen[h]) continue;
            seen[h] = at;
            Dl_info info;
            if (!dladdr(g_samples[i].frames[f], &info) || !info.dli_fname) continue;
            const char* const symbol = info.dli_sname ? info.dli_sname : "";
            k = snprintf(line, sizeof line, "a %llx %llx %s\t%s\n", (unsigned long long)at, (unsigned long long)(uintptr_t)info.dli_fbase, info.dli_fname, symbol);
            if ((size_t)k < sizeof line) {
                put(fd, line, (size_t)k);
                continue;
            }
            // (A C++ name can be of any length: in pieces, whole.)
            k = snprintf(line, sizeof line, "a %llx %llx ", (unsigned long long)at, (unsigned long long)(uintptr_t)info.dli_fbase);
            put(fd, line, (size_t)k);
            put(fd, info.dli_fname, strlen(info.dli_fname));
            put(fd, "\t", 1);
            put(fd, symbol, strlen(symbol));
            put(fd, "\n", 1);
        }
    if (seen) munmap(seen, cap * sizeof(uintptr_t));
#if defined(PLACE_PAGES)
    place_write(fd, put);
#endif
    unlock();
    close(fd);
}

HOOK void blit_alloc_write_out(void) {
    if (atomic_exchange(&g_written, 1)) return;
    hold();  // (a signal while it is written ends the program once it is whole)
    write_profile();
    release();
}

static void write_out(void) {
    if (g_map > 0) blit_heapmap_end();
    blit_alloc_write_out();
}

// (One that interrupts its thread while that has the lock waits until it is let go.)
static void on_signal(int sig) {
    if (t_held) {
        t_signal = sig;
        return;
    }
    write_out();
    signal(sig, SIG_DFL);
    raise(sig);
}

__attribute__((constructor)) static void start(void) {
    const char* rate = getenv("BLIT_ALLOC_RATE");
    if (rate && atol(rate) > 0) g_rate = (size_t)atol(rate);
    g_map = blit_heapmap_start();
    atexit(write_out);
    const char* out = getenv("BLIT_ALLOC_OUT");
    if (g_map > 0 && (!out || !*out)) return;  // (the map's file is as it was whatever ends the program: no signal is taken)
    pthread_atfork(lock, unlock, in_child);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#if defined(PLACE_PAGES)
    place_start();
#endif
    atomic_store(&g_ready, 1);
}

__attribute__((destructor)) static void stop(void) { write_out(); }

// ---------------------------------------------------------------- the allocator's names

// The hooks: each the real allocator's, noted.
HOOK void* blit_alloc_malloc(size_t n);
HOOK void* blit_alloc_calloc(size_t c, size_t n);
HOOK void* blit_alloc_realloc(void* old, size_t n);
HOOK void blit_alloc_free(void* p);
HOOK int blit_alloc_posix_memalign(void** out, size_t align, size_t n);

HOOK void* blit_alloc_malloc(size_t n) {
    void* p = REAL_MALLOC(n);
    noted(p, n);
    return p;
}
HOOK void* blit_alloc_calloc(size_t c, size_t n) {
    void* p = REAL_CALLOC(c, n);
    noted(p, c * n);
    return p;
}
HOOK void* blit_alloc_realloc(void* old, size_t n) {
    forget(old);
    void* p = REAL_REALLOC(old, n);
    noted(p, n);
    return p;
}
HOOK void blit_alloc_free(void* p) {
    forget(p);
    REAL_FREE(p);
}
#if defined(REAL_MEMALIGN)
HOOK int blit_alloc_posix_memalign(void** out, size_t align, size_t n) {
    const int rc = REAL_MEMALIGN(out, align, n);
    if (rc == 0) noted(*out, n);
    return rc;
}
#else
static void* memalign_noted(size_t align, size_t n) {
    void* p = __libc_memalign(align, n);
    noted(p, n);
    return p;
}
HOOK int blit_alloc_posix_memalign(void** out, size_t align, size_t n) {
    void* p = memalign_noted(align, n);
    if (!p) return ENOMEM;
    *out = p;
    return 0;
}
#endif

#if defined(BLIT_ALLOC_FALLBACK)
// (malloc's names left to the sanitizer's allocator, or to the program's.)
#elif defined(__APPLE__)
// dyld's interposing: each of these takes the place of the system's in
// every image but this one (where the names still mean the system's).
#define INTERPOSE(mine, theirs) \
    __attribute__((used)) static const struct { const void* a; const void* b; } interpose_##theirs __attribute__((section("__DATA,__interpose"))) = {(const void*)&mine, (const void*)&theirs}

INTERPOSE(blit_alloc_malloc, malloc);
INTERPOSE(blit_alloc_calloc, calloc);
INTERPOSE(blit_alloc_realloc, realloc);
INTERPOSE(blit_alloc_free, free);
INTERPOSE(blit_alloc_posix_memalign, posix_memalign);
#else
// LD_PRELOAD: these come before libc's, which they call by its own names.
void* malloc(size_t n) { return blit_alloc_malloc(n); }
void* calloc(size_t c, size_t n) { return blit_alloc_calloc(c, n); }
void* realloc(void* old, size_t n) { return blit_alloc_realloc(old, n); }
void free(void* p) { blit_alloc_free(p); }
int posix_memalign(void** out, size_t align, size_t n) { return blit_alloc_posix_memalign(out, align, n); }
void* aligned_alloc(size_t align, size_t n) { return memalign_noted(align, n); }
void* memalign(size_t align, size_t n) { return memalign_noted(align, n); }
#endif

// The allocation sampler (src/alloc/blit_alloc.c, built into this program
// with BLIT_ALLOC_NO_INTERPOSE: it takes none of malloc's names, and its
// hooks call malloc and free) under load: threads that allocate, grow,
// align and free at once through its hooks, every block filled and checked
// before it is freed, and some held to the end. Then what it writes out
// must say exactly that: every allocation counted, with its bytes, and
// held what was sampled and is still held, no more. In a BLIT_SANITIZE or
// BLIT_TSAN build the sampler is checked as it runs too. The live heap
// map's file (src/alloc/blit_heapmap.c, src/base/heapshare.h) is kept
// beside it, and must have every block held at the end, whole, and no other.
//
//   blit_alloc_stress_test [THREADS [OPERATIONS]]
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "heapshare.h"

void* blit_alloc_malloc(size_t n);
void* blit_alloc_calloc(size_t c, size_t n);
void* blit_alloc_realloc(void* old, size_t n);
void blit_alloc_free(void* p);
int blit_alloc_posix_memalign(void** out, size_t align, size_t n);
void blit_alloc_write_out(void);

enum { kRate = 4096, kSlots = 512, kHeld = 24, kBig = 2 * kRate };

static int g_ops = 200000;
static atomic_ullong g_allocs, g_bytes;

typedef struct {
    unsigned char* p;
    size_t n;
    unsigned char tag;
} Block;

static uint64_t next(uint64_t* s) {
    *s ^= *s << 13, *s ^= *s >> 7, *s ^= *s << 17;
    return *s;
}

static void fill(Block* b) {
    if (b->n) memset(b->p, b->tag, b->n);
}

static void check(const Block* b) {
    for (size_t i = 0; i < b->n; ++i)
        if (b->p[i] != b->tag) {
            fprintf(stderr, "block %p of %zu bytes changed at %zu: %02x, not %02x\n", (void*)b->p, b->n, i, b->p[i], b->tag);
            abort();
        }
}

static void counted(size_t n) {
    atomic_fetch_add(&g_allocs, 1);
    atomic_fetch_add(&g_bytes, n);
}

static size_t size_of(uint64_t r) {
    switch (r % 16) {
    case 0: return 0;
    case 1: return kRate + (r >> 8) % (4 * kRate);  // (as large as a stride, or larger: sampled more often)
    case 2: return 1 + (r >> 8) % 65536;
    default: return 1 + (r >> 8) % 256;
    }
}

static void* worker(void* arg) {
    uint64_t s = 0x9E3779B97F4A7C15ull * ((uintptr_t)arg + 1);
    Block slots[kSlots];
    memset(slots, 0, sizeof slots);
    for (int op = 0; op < g_ops; ++op) {
        const uint64_t r = next(&s);
        Block* b = &slots[(r >> 32) % kSlots];
        if (b->p) {
            check(b);
            if (r % 4 == 0) {  // grown, or shrunk
                const size_t n = size_of(next(&s)) + 1;
                unsigned char* p = blit_alloc_realloc(b->p, n);
                if (!p) abort();
                counted(n);
                const size_t kept = n < b->n ? n : b->n;
                for (size_t i = 0; i < kept; ++i)
                    if (p[i] != b->tag) {
                        fprintf(stderr, "realloc lost the block's bytes\n");
                        abort();
                    }
                b->p = p, b->n = n;
                fill(b);
            } else {
                blit_alloc_free(b->p);
                b->p = NULL;
            }
            continue;
        }
        const size_t n = size_of(next(&s));
        b->tag = (unsigned char)(r >> 16);
        switch (r % 3) {
        case 0: b->p = blit_alloc_malloc(n); break;
        case 1:
            b->p = blit_alloc_calloc(1, n);
            for (size_t i = 0; b->p && i < n; ++i)
                if (b->p[i]) {
                    fprintf(stderr, "calloc's block not zero\n");
                    abort();
                }
            break;
        default: {
            void* p = NULL;
            const size_t align = (size_t)16 << ((r >> 40) % 6);
            if (blit_alloc_posix_memalign(&p, align, n ? n : 1)) abort();
            if ((uintptr_t)p % align) {
                fprintf(stderr, "posix_memalign's block not aligned to %zu\n", align);
                abort();
            }
            b->p = p;
            if (!n) {  // (posix_memalign was asked for 1)
                counted(1);
                b->n = 0;
                continue;
            }
        }
        }
        if (!b->p && n) abort();
        counted(n);
        b->n = n;
        if (b->p) fill(b);
    }
    // All of them freed but a few large ones (each always sampled), held to the end.
    for (int i = 0; i < kSlots; ++i)
        if (slots[i].p) {
            check(&slots[i]);
            blit_alloc_free(slots[i].p);
        }
    for (int i = 0; i < kHeld; ++i) {
        void* p = blit_alloc_malloc(kBig);
        if (!p) abort();
        counted(kBig);
    }
    return NULL;
}

// The map's file as the threads left it.
static int map_wrong(unsigned long long want_held) {
    char path[320];
    snprintf(path, sizeof path, "%s/%d.heap", getenv("BLIT_HEAP_DIR"), (int)getpid());
    const int fd = open(path, O_RDONLY);
    HeapShareHead h;
    if (fd < 0 || pread(fd, &h, sizeof h, 0) != (ssize_t)sizeof h || h.magic != HEAPSHARE_MAGIC) return fprintf(stderr, "%s: no map\n", path), 1;
    unsigned long long whole = 0, big = 0, torn = 0, placeless = 0;
    for (uint32_t i = 0; i < h.blocks; ++i) {
        HeapShareBlock b;
        if (pread(fd, &b, sizeof b, (off_t)(HEAPSHARE_AT_BLOCKS + i * sizeof b)) != (ssize_t)sizeof b) return fprintf(stderr, "%s: cut short\n", path), 1;
        if (!b.addr) continue;
        if (b.check != heapshare_check(b.addr, b.size, b.spare, b.site, b.born)) ++torn;
        else ++whole, big += b.size == kBig, placeless += b.site <= HEAPSHARE_EARLY || b.site >= h.sites;
    }
    close(fd);
    unlink(path), rmdir(getenv("BLIT_HEAP_DIR"));
    printf("the map: %llu made, %llu freed, %llu held, in %u places\n", (unsigned long long)h.made, (unsigned long long)h.freed, whole, h.sites);
    int failed = 0;
    if (whole != want_held || big != want_held || torn || placeless) fprintf(stderr, "the map: %llu held (%llu of them large, %llu of no place), not %llu; %llu torn\n", whole, big, placeless, want_held, torn), failed = 1;
    if (h.made != atomic_load(&g_allocs) || h.made - h.freed != want_held || h.missed)
        fprintf(stderr, "the map: %llu made, %llu freed, %llu missed, of %llu\n", (unsigned long long)h.made, (unsigned long long)h.freed, (unsigned long long)h.missed, (unsigned long long)atomic_load(&g_allocs)), failed = 1;
    return failed;
}

int main(int argc, char** argv) {
    int threads = argc > 1 ? atoi(argv[1]) : 8;
    if (argc > 2) g_ops = atoi(argv[2]);
    if (threads < 1 || g_ops < 1) {
        fprintf(stderr, "usage: %s [THREADS [OPERATIONS]]\n", argv[0]);
        return 2;
    }
    // (The sampler reads its rate and where it writes as it starts: this program again, with both.)
    char out[256];
    if (!getenv("BLIT_ALLOC_OUT")) {
        snprintf(out, sizeof out, "%s/blit-alloc-stress-%d.txt", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
        char rate[32];
        snprintf(rate, sizeof rate, "%d", kRate);
        setenv("BLIT_ALLOC_RATE", rate, 1);
        setenv("BLIT_ALLOC_OUT", out, 1);
        char maps[300];
        snprintf(maps, sizeof maps, "%s.d", out);
        if (mkdir(maps, 0700)) return perror(maps), 1;
        setenv("BLIT_HEAP_DIR", maps, 1);
        execv(argv[0], argv);
        perror("execv");
        return 1;
    }
    snprintf(out, sizeof out, "%s", getenv("BLIT_ALLOC_OUT"));

    pthread_t t[64];
    if (threads > 64) threads = 64;
    for (int i = 0; i < threads; ++i)
        if (pthread_create(&t[i], NULL, worker, (void*)(uintptr_t)i)) abort();
    for (int i = 0; i < threads; ++i) pthread_join(t[i], NULL);
    blit_alloc_write_out();

    FILE* f = fopen(out, "r");
    if (!f) {
        perror(out);
        return 1;
    }
    char line[1 << 14];
    unsigned long long rate = 0, bytes = 0, allocs = 0, samples = 0, held = 0, held_big = 0;
    int version = 0;
    while (fgets(line, sizeof line, f)) {
        size_t weight, size;
        int live;
        if (sscanf(line, "blit-alloc %d", &version) == 1 || sscanf(line, "rate %llu", &rate) == 1 || sscanf(line, "total %llu %llu", &bytes, &allocs) == 2) continue;
        if (sscanf(line, "s %zu %zu %d", &weight, &size, &live) == 3) {
            ++samples;
            if (weight < size || weight < kRate) {
                fprintf(stderr, "a sample weighs %zu, for %zu bytes\n", weight, size);
                return 1;
            }
            if (live) ++held, held_big += size == kBig;
        }
    }
    fclose(f);
    unlink(out);
    const unsigned long long want_held = (unsigned long long)threads * kHeld;
    printf("%d threads, %d operations each: %llu allocations, %llu bytes, %llu sampled, %llu held\n", threads, g_ops, allocs, bytes, samples, held);
    int failed = 0;
    if (version != 1 || rate != kRate) fprintf(stderr, "header: version %d, rate %llu\n", version, rate), failed = 1;
    if (allocs != atomic_load(&g_allocs) || bytes != atomic_load(&g_bytes))
        fprintf(stderr, "counted %llu allocations of %llu bytes, not %llu of %llu\n", allocs, bytes, (unsigned long long)atomic_load(&g_allocs),
                (unsigned long long)atomic_load(&g_bytes)),
            failed = 1;
    if (held != want_held || held_big != want_held) fprintf(stderr, "%llu held (%llu of them large), not %llu\n", held, held_big, want_held), failed = 1;
    if (samples < want_held + 1000) fprintf(stderr, "only %llu samples\n", samples), failed = 1;
    return failed | map_wrong(want_held);
}

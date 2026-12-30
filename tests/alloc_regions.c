// The live heap map's side in a program (src/alloc/blit_heapmap.c, built into
// this one with BLIT_HEAPMAP_WAIT): the allocator's memory has grown when a
// look at all of it is due but may not be had yet, the last one having taken
// long (here: said to). What is asked for by itself, the main heap's end and
// on a Mac a block's own region, must be in the file at once: a program that
// then allocates nothing more would have its blocks in no arena.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach/vm_statistics.h>
#endif

#include "../src/alloc/blit_heapmap.h"
#include "heapshare.h"

enum { kGrown = 1 << 20 };

// The map asks the allocator how large a block is, and the ones here are not
// from it: AddressSanitizer would end the program for that.
const char* __asan_default_options(void);
const char* __asan_default_options(void) { return "check_malloc_usable_size=0"; }

// Memory as the allocator would ask for more.
static char* grown(void) {
#if defined(__APPLE__)
    char* p = mmap(NULL, kGrown, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, VM_MAKE_TAG(VM_MEMORY_MALLOC_SMALL), 0);
    return p == MAP_FAILED ? NULL : p;
#else
    char* p = sbrk(kGrown);
    return p == (char*)-1 ? NULL : p;
#endif
}

static int placed(const char* file, const void* block) {
    const int fd = open(file, O_RDONLY);
    if (fd < 0) return perror(file), -1;
    const char* m = mmap(NULL, HEAPSHARE_BYTES, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return perror("mmap"), -1;
    const HeapShareHead* h = (const void*)m;
    const HeapShareRegion* r = (const void*)(m + HEAPSHARE_AT_REGIONS);
    int in = 0;
    for (uint32_t i = 0; i < h->regions; ++i) in |= (uint64_t)(uintptr_t)block >= r[i].lo && (uint64_t)(uintptr_t)block < r[i].hi;
    munmap((void*)m, HEAPSHARE_BYTES);
    return in;
}

int main(void) {
    char dir[1024], file[1100];
    snprintf(dir, sizeof dir, "%s/blit-alloc-regions-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(dir)) return perror(dir), 1;
    snprintf(file, sizeof file, "%s/%ld.heap", dir, (long)getpid());
    setenv("BLIT_HEAP_DIR", dir, 1);
    if (!grown() || !blit_heapmap_start()) return fprintf(stderr, "the map did not start\n"), 1;
    int failed = 0;
    // (Soon after the look at the start, and when the next is due but not to be had.)
    static const int kAfterMs[] = {0, 150};
    for (int i = 0; i < 2; ++i) {
        usleep((useconds_t)kAfterMs[i] * 1000);
        char* const p = grown();
        if (!p) return perror("more memory"), 1;
        if (placed(file, p + 4096) != 0) fprintf(stderr, "%d ms on: known before it was handed out\n", kAfterMs[i]), failed = 1;
        blit_heapmap_note(p + 4096, 1000);
        if (placed(file, p + 4096) != 1) fprintf(stderr, "%d ms on: a block in no region\n", kAfterMs[i]), failed = 1;
    }
    unlink(file);
    rmdir(dir);
    return failed;
}

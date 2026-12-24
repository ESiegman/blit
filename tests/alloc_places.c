// The allocation sampler asking which memory node its blocks' pages are on
// (src/alloc/blit_alloc.c, built into this program with BLIT_ALLOC_PLACES_TEST:
// the kernel's answers are made up here, as this machine may have one node).
// A block that half is touched of, moved while it is held; one freed before
// anything looked at it but the free itself; and one larger than the pages
// looked at. What is written must say where each landed, and each move.
#define _GNU_SOURCE
#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void* blit_alloc_malloc(size_t n);
void blit_alloc_free(void* p);
void blit_alloc_write_out(void);
long blit_alloc_test_pages(unsigned long n, void** pages, int* status);
int blit_alloc_test_node(void);

static atomic_uintptr_t g_half;  // from here on, no page is touched (0: all are)
static atomic_uintptr_t g_end;
static atomic_int g_node, g_asked;

long blit_alloc_test_pages(unsigned long n, void** pages, int* status) {
    for (unsigned long i = 0; i < n; ++i) {
        const uintptr_t at = (uintptr_t)pages[i];
        status[i] = at >= atomic_load(&g_half) && at < atomic_load(&g_end) ? -ENOENT : atomic_load(&g_node);
    }
    atomic_fetch_add(&g_asked, 1);
    return 0;
}
int blit_alloc_test_node(void) { return 1; }

static void looked_again(void) {  // (two whole rounds: one may be under way)
    const int from = atomic_load(&g_asked);
    for (int i = 0; i < 20000 && atomic_load(&g_asked) < from + 2; ++i) usleep(1000);
    if (atomic_load(&g_asked) < from + 2) {
        fprintf(stderr, "the sampler did not look\n");
        exit(1);
    }
}

int main(int argc, char** argv) {
    (void)argc;
    char out[256];
    if (!getenv("BLIT_ALLOC_OUT")) {  // (it reads what it is to do as it starts: this program again)
        snprintf(out, sizeof out, "%s/blit-alloc-places-%d.txt", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
        setenv("BLIT_ALLOC_RATE", "4096", 1);
        setenv("BLIT_ALLOC_OUT", out, 1);
        setenv("BLIT_ALLOC_PLACE_MS", "2", 1);
        execv(argv[0], argv);
        perror("execv");
        return 1;
    }
    snprintf(out, sizeof out, "%s", getenv("BLIT_ALLOC_OUT"));

    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    void* raw = blit_alloc_malloc(17 * page);  // (sampled as it is larger than a stride)
    if (!raw) return 1;
    const uintptr_t first = (uintptr_t)raw & ~(uintptr_t)(page - 1), last = ((uintptr_t)raw + 17 * page - 1) & ~(uintptr_t)(page - 1);
    const int pages = (int)((last - first) / page) + 1, touched = 8;
    atomic_store(&g_end, last + page);
    atomic_store(&g_half, first + (uintptr_t)touched * page);
    // (Pages it looked at before those two lines are on node 0 already: only where the rest are is asked of below.)
    looked_again();
    atomic_store(&g_node, 2);
    looked_again();
    void* brief = blit_alloc_malloc(page);
    blit_alloc_free(brief);
    void* large = blit_alloc_malloc(1000 * page);
    looked_again();
    blit_alloc_write_out();

    FILE* f = fopen(out, "r");
    if (!f) {
        perror(out);
        return 1;
    }
    char line[4096];
    int failed = 0, places = 0, moved = 0, blocks = 0;
    while (fgets(line, sizeof line, f)) {
        size_t at, size;
        int ran, n, untouched, unread, node, count, every, err, from, to, used = 0;
        unsigned ms, many;
        if (sscanf(line, "place %zu %d %u %d", &size, &every, &ms, &err) == 4) {
            places = 1;
            if (size != page || every != 2 || err) fprintf(stderr, "%s", line), failed = 1;
        } else if (sscanf(line, "n %zu %d %d %d %d%n", &at, &ran, &n, &untouched, &unread, &used) == 5) {
            ++blocks;
            if (ran != 1 || unread) fprintf(stderr, "ran elsewhere: %s", line), failed = 1;
            if (sscanf(line + used, " %d:%d", &node, &count) != 2) fprintf(stderr, "landed nowhere: %s", line), failed = 1;
            else if (at == 0 && (n != pages || node != 0 || count + untouched != n || count < touched)) fprintf(stderr, "the first block: %s", line), failed = 1;
            else if (at == 1 && (node != 2 || untouched)) fprintf(stderr, "the one freed at once: %s", line), failed = 1;
            else if (at == 2 && (n != 64 || node != 2 || count != 64)) fprintf(stderr, "the large one: %s", line), failed = 1;
        } else if (sscanf(line, "m %zu %u %d %d %u", &at, &ms, &from, &to, &many) == 5) {
            if (at != 0 || from != 0 || to != 2) fprintf(stderr, "moved: %s", line), failed = 1;
            moved += (int)many;
        }
    }
    fclose(f);
    unlink(out);
    if (!places || blocks != 3) fprintf(stderr, "%d blocks placed, not 3\n", blocks), failed = 1;
    if (moved < touched) fprintf(stderr, "%d pages moved, not %d\n", moved, touched), failed = 1;
    blit_alloc_free(raw);
    blit_alloc_free(large);
    printf("%d blocks, %d pages moved\n", blocks, moved);
    return failed;
}

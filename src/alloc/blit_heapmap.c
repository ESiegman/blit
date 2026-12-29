// The live heap map, from inside the program (blit's allocator with
// BLIT_HEAP_DIR set: docs/debug-and-profile.md, "A live heap map"): every
// block held, where it was allocated and when, and the memory the
// allocator has, kept in a file of the process's own (heapshare.h) that
// blit reads as the program runs. Every allocation is kept, none sampled,
// each with its stack; the allocator's own answers are not changed.
//
// One lock guards what is written. Nothing that can take the loader's lock
// (dladdr, the stack walked) runs under it: another thread may hold that
// one and be allocating.
#define _GNU_SOURCE
#include "blit_heapmap.h"

#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#include "heapshare.h"

enum { kStack = HEAPSHARE_DEPTH + 8, kScanMs = 100 };

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static HeapShareHead* g_head;  // (null: not kept)
static HeapShareSite* g_sites;
static HeapShareFrame* g_frames;
static HeapShareImage* g_images;
static HeapShareRegion* g_regions;
static HeapShareBlock* g_blocks;
static uint64_t g_began;
// Records freed, to be used again: a chain through this process's own memory.
static uint32_t* g_free_next;
static uint32_t g_free;  // (a record's number and 1; 0: none)
// Tables by address, by stack and by place (open addressing): the key, then
// the record's number. Never through the allocator.
typedef struct {
    uint64_t* at;
    size_t cap, n;
} Table;
static Table g_by_addr, g_by_stack, g_by_place;
static atomic_ullong g_scanned;  // (when the regions were last looked at, ms)
static atomic_uint g_scan_wait = 1;  // (and how long until they may be again: BLIT_HEAPMAP_WAIT, always that, for tests/alloc_regions.c)
static atomic_ullong g_unplaced;  // (a block seen since in none of them)
static atomic_flag g_scanning = ATOMIC_FLAG_INIT;
static __thread int t_inside;  // (what the map allocates itself is not kept)

static void* own_memory(size_t n) {
    void* p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static uint64_t mixed(uint64_t k) {
    k *= 0x9E3779B97F4A7C15ull;
    return k ^ (k >> 29);
}

// Where a key is, or the empty place it would be in. (Keys are never 0.)
static size_t place_of(const Table* t, uint64_t key) {
    size_t k = mixed(key) & (t->cap - 1);
    while (t->at[2 * k] && t->at[2 * k] != key) k = (k + 1) & (t->cap - 1);
    return k;
}

static int table_put(Table* t, uint64_t key, uint64_t value) {
    if (t->n * 2 >= t->cap) {
        Table more = {NULL, t->cap ? t->cap * 2 : 4096, t->n};
        more.at = own_memory(more.cap * 2 * sizeof(uint64_t));
        if (!more.at) return 0;
        for (size_t i = 0; i < t->cap; ++i)
            if (t->at[2 * i]) {
                const size_t k = place_of(&more, t->at[2 * i]);
                more.at[2 * k] = t->at[2 * i], more.at[2 * k + 1] = t->at[2 * i + 1];
            }
        if (t->at) munmap(t->at, t->cap * 2 * sizeof(uint64_t));
        *t = more;
    }
    const size_t k = place_of(t, key);
    if (!t->at[2 * k]) ++t->n;
    t->at[2 * k] = key, t->at[2 * k + 1] = value;
    return 1;
}

static int table_find(const Table* t, uint64_t key, uint64_t* value) {
    if (!t->cap) return 0;
    const size_t k = place_of(t, key);
    if (!t->at[2 * k]) return 0;
    *value = t->at[2 * k + 1];
    return 1;
}

// Taken out, those after it moved back over its place: no tombstones.
static int table_take(Table* t, uint64_t key, uint64_t* value) {
    if (!t->cap) return 0;
    size_t k = place_of(t, key);
    if (!t->at[2 * k]) return 0;
    *value = t->at[2 * k + 1];
    t->at[2 * k] = 0;
    --t->n;
    for (size_t j = (k + 1) & (t->cap - 1); t->at[2 * j]; j = (j + 1) & (t->cap - 1)) {
        const size_t want = mixed(t->at[2 * j]) & (t->cap - 1);
        if (((j - want) & (t->cap - 1)) >= ((j - k) & (t->cap - 1))) {
            t->at[2 * k] = t->at[2 * j], t->at[2 * k + 1] = t->at[2 * j + 1];
            t->at[2 * j] = 0;
            k = j;
        }
    }
    return 1;
}

static void copy_name(char* to, size_t room, const char* from) {
    const size_t n = strlen(from);
    // (A path too long keeps its end, a name its start.)
    memcpy(to, from[0] == '/' && n >= room ? from + (n - room + 1) : from, n >= room ? room - 1 : n);
    to[n >= room ? room - 1 : n] = 0;
}

// What the counts and tables of the file say is used, to the reader: after what is counted.
static void used(uint32_t* count, uint32_t n) { __atomic_store_n(count, n, __ATOMIC_RELEASE); }

// ---------------------------------------------------------------- the allocator's memory

static int region_put(uint32_t* n, uint64_t lo, uint64_t hi, const char* name) {
    if (*n >= HEAPSHARE_REGIONS) return 0;
    HeapShareRegion* r = &g_regions[(*n)++];
    r->lo = lo, r->hi = hi;
    copy_name(r->name, sizeof r->name, name);
    return 1;
}

#if defined(__APPLE__)
static const char* tag_name(unsigned tag) {
    switch (tag) {
        case VM_MEMORY_MALLOC: return "MALLOC";
        case VM_MEMORY_MALLOC_SMALL: return "MALLOC_SMALL";
        case VM_MEMORY_MALLOC_LARGE: return "MALLOC_LARGE";
        case VM_MEMORY_MALLOC_HUGE: return "MALLOC_HUGE";
        case VM_MEMORY_MALLOC_TINY: return "MALLOC_TINY";
        case VM_MEMORY_MALLOC_LARGE_REUSABLE: return "MALLOC_LARGE";
        case VM_MEMORY_MALLOC_LARGE_REUSED: return "MALLOC_LARGE";
        case VM_MEMORY_MALLOC_NANO: return "MALLOC_NANO";
        case 12: return "MALLOC_MEDIUM";  // (VM_MEMORY_MALLOC_MEDIUM, in newer SDKs only)
        default: return NULL;
    }
}
static uint32_t regions_read(void) {
    uint32_t n = 0;
    mach_vm_address_t at = 0;
    natural_t depth = 0;
    for (;;) {
        mach_vm_size_t size = 0;
        vm_region_submap_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;
        if (mach_vm_region_recurse(mach_task_self(), &at, &size, &depth, (vm_region_recurse_info_t)&info, &count) != KERN_SUCCESS) break;
        if (info.is_submap) {
            ++depth;
            continue;
        }
        const char* name = tag_name(info.user_tag);
        if (name && (info.protection & VM_PROT_WRITE)) {
            // (Those side by side of one kind are one.)
            if (n && g_regions[n - 1].hi == at && !strcmp(g_regions[n - 1].name, name)) g_regions[n - 1].hi = at + size;
            else if (!region_put(&n, at, at + size, name)) break;
        }
        at += size;
    }
    return n;
}
// The region a block is in, added to those known, or one of them grown to it:
// asked for by itself, which costs little. (A large block's is its own, and
// the map shows it without.)
static void region_find(uint64_t p) {
    mach_vm_address_t at;
    mach_vm_size_t size;
    natural_t depth = 0;
    vm_region_submap_info_data_64_t info;
    for (;;) {
        at = (mach_vm_address_t)p, size = 0;
        mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;
        if (mach_vm_region_recurse(mach_task_self(), &at, &size, &depth, (vm_region_recurse_info_t)&info, &count) != KERN_SUCCESS) return;
        if (!info.is_submap) break;
        ++depth;
    }
    const char* name = tag_name(info.user_tag);
    if (!name || at > p || !strcmp(name, "MALLOC_LARGE") || !strcmp(name, "MALLOC_HUGE")) return;
    uint32_t n = g_head->regions, i = 0;
    while (i < n && (strcmp(g_regions[i].name, name) || at > g_regions[i].hi || at + size < g_regions[i].lo)) ++i;
    const uint32_t turn = g_head->regions_turn;
    __atomic_store_n(&g_head->regions_turn, turn + 1, __ATOMIC_SEQ_CST);
    if (i == n) (void)region_put(&n, at, at + size, name);
    else {
        if (at < g_regions[i].lo) g_regions[i].lo = at;
        if (at + size > g_regions[i].hi) g_regions[i].hi = at + size;
    }
    used(&g_head->regions, n);
    __atomic_store_n(&g_head->regions_turn, turn + 2, __ATOMIC_SEQ_CST);
}
#else
// /proc/self/maps: "LO-HI rw-p OFFSET DEV INODE   [heap]", a line each. The
// memory that no file is mapped into, which can be written: the reader
// takes those that hold blocks.
static uint64_t hex_read(const char** p) {
    uint64_t v = 0;
    for (;; ++*p) {
        const char c = **p;
        if (c >= '0' && c <= '9') v = v * 16 + (uint64_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + (uint64_t)(c - 'a' + 10);
        else return v;
    }
}
static uint32_t regions_read(void) {
    static char buf[16384];  // (one thread at a time: g_scanning)
    uint32_t n = 0;
    const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    size_t have = 0;
    for (;;) {
        const ssize_t got = read(fd, buf + have, sizeof buf - 1 - have);
        if (got > 0) have += (size_t)got;
        buf[have] = 0;
        char* line = buf;
        for (char* nl; (nl = strchr(line, '\n')); line = nl + 1) {
            *nl = 0;
            const char* p = line;
            const uint64_t lo = hex_read(&p);
            if (*p++ != '-') continue;
            const uint64_t hi = hex_read(&p);
            if (*p++ != ' ' || p[0] != 'r' || p[1] != 'w' || p[3] != 'p') continue;
            const char* name = p;
            for (int word = 0; word < 4 && name; ++word) {  // (past the rights, the offset, the device and the inode)
                name = strchr(name, ' ');
                if (name) ++name;
            }
            while (name && *name == ' ') ++name;
            if (!name) name = "";
            if (*name == '/' || (*name == '[' && strcmp(name, "[heap]") && strncmp(name, "[anon", 5))) continue;
            if (!region_put(&n, lo, hi, name)) break;
        }
        have = strlen(line);
        memmove(buf, line, have);
        if (got <= 0 || have >= sizeof buf - 1) break;
    }
    close(fd);
    return n;
}
#endif

// The allocator's memory looked at again: now and then, and at once for a
// block (`p`) in none of what is known (a heap that grew, a new arena), but
// for at most a fiftieth of the time: one found too soon after the last look
// is kept for the next call. The main heap's end is asked for by itself, and
// so is a block's region on a Mac: also where the whole is due but may not be
// looked at yet (after a look that took long, on a busy machine: a program
// that did all its allocating then had its blocks in no arena).
static void regions_look(uint64_t now, uint64_t p) {
    static __thread uint64_t t_lo, t_hi;  // (the region this thread's last block was in)
    const uint64_t since = now + 1 - atomic_load(&g_scanned);
    const int due = !p || (since >= kScanMs && since >= atomic_load(&g_scan_wait));
    if (!due && p >= t_lo && p < t_hi) {
        if (!(p = atomic_load(&g_unplaced))) return;
    }
    if (atomic_flag_test_and_set(&g_scanning)) return;
    int known = 0;
    for (uint32_t i = 0; !due && i < g_head->regions && !known; ++i)
        if (p >= g_regions[i].lo && p < g_regions[i].hi) known = 1, t_lo = g_regions[i].lo, t_hi = g_regions[i].hi;
#if defined(__APPLE__)
    if (!due && !known) region_find(p), known = 1;
#else
    HeapShareRegion* heap = NULL;
    for (uint32_t i = 0; !due && i < g_head->regions && !known; ++i)
        if (!strcmp(g_regions[i].name, "[heap]")) heap = &g_regions[i];
    if (heap && p >= heap->hi) {
        const uint64_t end = (uint64_t)(uintptr_t)sbrk(0);
        if (p < end && end != ~0ull) __atomic_store_n(&heap->hi, end, __ATOMIC_RELEASE), known = 1;
    }
#endif
    if (known) {
        if (atomic_load(&g_unplaced) == p) atomic_store(&g_unplaced, 0);
    } else if (p && since < atomic_load(&g_scan_wait)) {
        atomic_store(&g_unplaced, p);
    } else {
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        atomic_store(&g_scanned, now + 1);
        const uint32_t turn = g_head->regions_turn;
        __atomic_store_n(&g_head->regions_turn, turn + 1, __ATOMIC_SEQ_CST);
        used(&g_head->regions, regions_read());
        __atomic_store_n(&g_head->regions_turn, turn + 2, __ATOMIC_SEQ_CST);
        clock_gettime(CLOCK_MONOTONIC, &b);
        const int64_t us = (int64_t)(b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000;
#if defined(BLIT_HEAPMAP_WAIT)
        (void)us;
        atomic_store(&g_scan_wait, BLIT_HEAPMAP_WAIT);
#else
        atomic_store(&g_scan_wait, us < 50 ? 2u : us > 5000 ? 250u : (unsigned)(us / 20));  // (us * 50 / 1000)
#endif
        atomic_store(&g_unplaced, 0);
    }
    atomic_flag_clear(&g_scanning);
}

// ---------------------------------------------------------------- where blocks are from

// A new stack's frames, each place once, with the image it is in and the
// name dladdr gives: looked up before the lock is taken.
static void site_fill(uint32_t site, void* const* frames, int n) {
    Dl_info info[kStack];
    int have[kStack];
    Dl_info self;
    const int know_self = dladdr((void*)&g_lock, &self);
    int from = 0;
    for (int i = 0; i < n; ++i) have[i] = dladdr(frames[i], &info[i]);
#if !defined(BLIT_ALLOC_NO_INTERPOSE)
    while (from < n && know_self && have[from] && info[from].dli_fbase == self.dli_fbase) ++from;  // (the allocator's own hooks)
#else
    (void)know_self;
#endif
    pthread_mutex_lock(&g_lock);
    HeapShareSite* s = &g_sites[site];
    uint32_t depth = 0;
    for (int i = from; i < n && depth < HEAPSHARE_DEPTH; ++i) {
        uint64_t place = 0;
        const uint64_t key = (uint64_t)(uintptr_t)frames[i];
        if (!key) break;
        if (!table_find(&g_by_place, key, &place)) {
            if (g_head->frames >= HEAPSHARE_FRAMES) break;
            place = g_head->frames;
            HeapShareFrame* f = &g_frames[place];
            f->addr = key;
            f->image = HEAPSHARE_IMAGES;
            if (have[i] && info[i].dli_fname) {
                uint32_t k = 0;
                while (k < g_head->images && g_images[k].base != (uint64_t)(uintptr_t)info[i].dli_fbase) ++k;
                if (k == g_head->images && k < HEAPSHARE_IMAGES) {
                    g_images[k].base = (uint64_t)(uintptr_t)info[i].dli_fbase;
                    copy_name(g_images[k].path, sizeof g_images[k].path, info[i].dli_fname);
                    used(&g_head->images, k + 1);
                }
                f->image = k;
                if (info[i].dli_sname) copy_name(f->name, sizeof f->name, info[i].dli_sname);
            }
            used(&g_head->frames, (uint32_t)place + 1);
            if (!table_put(&g_by_place, key, place)) break;
        }
        s->frame[depth++] = (uint32_t)place;
    }
    __atomic_store_n(&s->depth, depth, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_lock);
}

// What was handed out before the map began (the loader's, the C++ library's
// own pool): kept to be put in it then, by no stack.
static struct {
    void* p;
    size_t size;
} g_early[4096];
static int g_early_n, g_early_on = 1;

static size_t whole_of(void* p) {
#if defined(__APPLE__)
    return malloc_size(p);
#else
    return malloc_usable_size(p);
#endif
}

// A block kept (under the lock).
static void block_put(HeapShareHead* h, void* p, size_t size, size_t whole, uint32_t site, uint64_t now) {
    uint64_t old = 0;
    uint32_t slot = 0;
    HeapShareBlock* b = NULL;
    if (table_find(&g_by_addr, (uint64_t)(uintptr_t)p, &old)) {
        // (Freed where the map never saw it, and handed out again.)
        slot = (uint32_t)old, b = &g_blocks[slot];
        g_sites[b->site].bytes -= b->size, ++g_sites[b->site].freed;
        h->bytes -= b->size, ++h->freed;
    } else if (g_free) {
        slot = g_free - 1, b = &g_blocks[slot];
        g_free = g_free_next[slot];
    } else if (h->blocks < HEAPSHARE_BLOCKS) {
        slot = h->blocks, b = &g_blocks[slot];
        used(&h->blocks, slot + 1);
    }
    if (b && !table_put(&g_by_addr, (uint64_t)(uintptr_t)p, slot)) {
        __atomic_store_n(&b->addr, 0, __ATOMIC_RELEASE);
        g_free_next[slot] = g_free, g_free = slot + 1;
        b = NULL;
    }
    if (!b) {
        ++h->missed;
        return;
    }
    __atomic_store_n(&b->addr, 0, __ATOMIC_SEQ_CST);
    b->size = size, b->spare = whole > size ? (whole - size > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)(whole - size)) : 0;
    b->site = site, b->born = (uint32_t)now;
    b->check = heapshare_check((uint64_t)(uintptr_t)p, b->size, b->spare, b->site, b->born);
    __atomic_store_n(&b->addr, (uint64_t)(uintptr_t)p, __ATOMIC_RELEASE);
    g_sites[site].bytes += size, ++g_sites[site].made;
    h->bytes += size, ++h->made;
    if (h->bytes > h->most) h->most = h->bytes;
    if (now > h->now) h->now = now;
}

void blit_heapmap_note(void* p, size_t size) {
    if (!p) return;
    if (!g_head && g_early_on) {
        pthread_mutex_lock(&g_lock);
        if (g_early_n < (int)(sizeof g_early / sizeof *g_early)) g_early[g_early_n].p = p, g_early[g_early_n++].size = size;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (!g_head || t_inside) return;
    t_inside = 1;
    void* frames[kStack];
    const int n = backtrace(frames, kStack);
    uint64_t stack = 1469598103934665603ull;
    for (int i = 0; i < n; ++i) stack = (stack ^ (uint64_t)(uintptr_t)frames[i]) * 1099511628211ull;
    if (!stack) stack = 1;
    const size_t whole = whole_of(p);
    const uint64_t now = now_ms() - g_began;
    int fresh = 0;
    uint64_t site = 0;
    pthread_mutex_lock(&g_lock);
    HeapShareHead* const h = g_head;
    if (!h) {  // (a child of fork's, since)
        pthread_mutex_unlock(&g_lock);
        t_inside = 0;
        return;
    }
    if (!table_find(&g_by_stack, stack, &site) && h->sites < HEAPSHARE_SITES && table_put(&g_by_stack, stack, h->sites)) {
        site = h->sites, fresh = 1;
        used(&h->sites, h->sites + 1);
    }
    block_put(h, p, size, whole, (uint32_t)site, now);
    pthread_mutex_unlock(&g_lock);
    if (fresh) site_fill((uint32_t)site, frames, n);
    regions_look(now, (uint64_t)(uintptr_t)p);
    t_inside = 0;
}

void blit_heapmap_forget(void* p) {
    if (!p) return;
    if (!g_head && g_early_on) {
        pthread_mutex_lock(&g_lock);
        for (int i = g_early_n; i-- > 0;)
            if (g_early[i].p == p) {
                g_early[i] = g_early[--g_early_n];
                break;
            }
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (!g_head || t_inside) return;
    uint64_t slot = 0;
    const uint64_t now = now_ms() - g_began;
    pthread_mutex_lock(&g_lock);
    HeapShareHead* const h = g_head;
    if (h && table_take(&g_by_addr, (uint64_t)(uintptr_t)p, &slot)) {
        HeapShareBlock* b = &g_blocks[slot];
        __atomic_store_n(&b->addr, 0, __ATOMIC_RELEASE);
        g_sites[b->site].bytes -= b->size, ++g_sites[b->site].freed;
        h->bytes -= b->size, ++h->freed;
        g_free_next[slot] = g_free, g_free = (uint32_t)slot + 1;
        if (now > h->now) h->now = now;
    }
    pthread_mutex_unlock(&g_lock);
    if (h && atomic_load(&g_unplaced)) {
        t_inside = 1;
        regions_look(now, atomic_load(&g_unplaced));
        t_inside = 0;
    }
}

// ---------------------------------------------------------------- the file

// A child made by fork without exec shares the file's memory: it lets go of
// it, and is not kept. (One that execs starts again, with a file of its own.)
// Nothing the forking thread allocates or frees meanwhile is noted: a Mac's
// libraries get themselves ready for the fork, and then the child ready to
// run, while the lock is held and before in_child is called.
static void before_fork(void) {
    ++t_inside;
    pthread_mutex_lock(&g_lock);
}
static void after_fork(void) {
    pthread_mutex_unlock(&g_lock);
    --t_inside;
}
static void in_child(void) {
    // (Not unlocked: a Mac's lock is its thread's, and the child's is another, which it stops.)
    static const pthread_mutex_t fresh = PTHREAD_MUTEX_INITIALIZER;
    g_head = NULL;
    memcpy(&g_lock, &fresh, sizeof g_lock);
    --t_inside;
}

int blit_heapmap_start(void) {
    const char* dir = getenv("BLIT_HEAP_DIR");
    if (g_head) return 1;
    if (!dir || !*dir) {
        g_early_on = 0;
        return 0;
    }
    char path[1200], part[1220];
    if ((size_t)snprintf(path, sizeof path, "%s/%ld.heap", dir, (long)getpid()) >= sizeof path) return g_early_on = 0;
    snprintf(part, sizeof part, "%s.new", path);
    const int fd = open(part, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return g_early_on = 0;
    void* m = MAP_FAILED;
    if (ftruncate(fd, (off_t)HEAPSHARE_BYTES) == 0) m = mmap(NULL, HEAPSHARE_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    g_free_next = own_memory(sizeof(uint32_t) * HEAPSHARE_BLOCKS);
    if (m == MAP_FAILED || !g_free_next) {
        unlink(part);
        return g_early_on = 0;
    }
    t_inside = 1;
    char* const base = m;
    HeapShareHead* h = m;
    g_sites = (HeapShareSite*)(void*)(base + HEAPSHARE_AT_SITES);
    g_frames = (HeapShareFrame*)(void*)(base + HEAPSHARE_AT_FRAMES);
    g_images = (HeapShareImage*)(void*)(base + HEAPSHARE_AT_IMAGES);
    g_regions = (HeapShareRegion*)(void*)(base + HEAPSHARE_AT_REGIONS);
    g_blocks = (HeapShareBlock*)(void*)(base + HEAPSHARE_AT_BLOCKS);
    g_began = now_ms();
    h->pid = (uint32_t)getpid();
    h->sites = HEAPSHARE_EARLY + 1;
#if defined(__APPLE__)
    copy_name(h->allocator, sizeof h->allocator, "macOS malloc");
    copy_name(h->program, sizeof h->program, getprogname() ? getprogname() : "");
#else
    copy_name(h->allocator, sizeof h->allocator, "glibc malloc");
    copy_name(h->program, sizeof h->program, program_invocation_short_name ? program_invocation_short_name : "");
#endif
    // (The first stack walked loads the unwinder, which allocates: now, not in the program's first malloc.)
    void* warm[4];
    (void)backtrace(warm, 4);
    h->magic = HEAPSHARE_MAGIC;
    const int ok = rename(part, path) == 0;
    if (ok) {
        pthread_atfork(before_fork, after_fork, in_child);
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < g_early_n; ++i) block_put(h, g_early[i].p, g_early[i].size, whole_of(g_early[i].p), HEAPSHARE_EARLY, 0);
        g_head = h;
        pthread_mutex_unlock(&g_lock);
        regions_look(0, 0);
    }
    g_early_on = 0;
    t_inside = 0;
    return ok;
}

void blit_heapmap_end(void) {
    if (!g_head || t_inside) return;
    t_inside = 1;
    const uint64_t now = now_ms() - g_began;
    regions_look(now, 0);
    g_head->now = now;
    __atomic_store_n(&g_head->ended, 1, __ATOMIC_RELEASE);
    t_inside = 0;
}

/* The live heap map's file, as a program run with blit's allocator writes it
 * (src/alloc/blit_heapmap.c) and blit reads it as the program runs
 * (src/editor/heapfile.cpp): one file for each process, mapped into it and
 * shared, sparse, so that what is not used takes no room. It stays as it was
 * when the program ends or crashes. In the machine's own byte order: it is
 * read where it was written. C, for both sides.
 *
 * A header, then tables, each of records of one size, filled from the start:
 * how many are used is in the header, and only grows. */
#ifndef BLIT_HEAPSHARE_H
#define BLIT_HEAPSHARE_H

#include <stdint.h>

#define HEAPSHARE_MAGIC 0x31504D5048544C42ull /* "BLTHPMP1" */

enum {
    HEAPSHARE_BLOCKS = 1 << 22,  /* the most blocks held at once that are kept */
    HEAPSHARE_SITES = 1 << 16,   /* the most call stacks */
    HEAPSHARE_FRAMES = 1 << 17,  /* the most places in them */
    HEAPSHARE_IMAGES = 1 << 10,  /* the program and its libraries */
    HEAPSHARE_REGIONS = 1 << 11, /* the memory the allocator has */
    HEAPSHARE_DEPTH = 28,        /* a stack's innermost frames */
    HEAPSHARE_EARLY = 1          /* the site of what was allocated before the map began */
};

/* A block held. `addr` is 0 in one not used; `check` is heapshare_check of
 * the rest, so that a record read half written is known and left out. */
typedef struct {
    uint64_t addr;
    uint64_t size;  /* as asked for */
    uint32_t spare; /* what the allocator gave beyond that */
    uint32_t site;
    uint32_t born;  /* ms since the program began */
    uint32_t check;
} HeapShareBlock;

/* Where blocks were allocated: a stack, and what it has allocated and freed
 * so far. Site 0 is every stack past the most there are, HEAPSHARE_EARLY
 * what the loader and the libraries allocated before the map began: neither
 * has frames. */
typedef struct {
    uint64_t made, freed, bytes; /* (bytes: held now) */
    uint32_t depth;              /* 0 until its frames are in */
    uint32_t frame[HEAPSHARE_DEPTH];
    uint32_t unused;
} HeapShareSite;

/* A return address: the image it is in (HEAPSHARE_IMAGES: none known), and
 * the name dladdr has for it. */
typedef struct {
    uint64_t addr;
    uint32_t image;
    char name[116];
} HeapShareFrame;

typedef struct {
    uint64_t base;
    char path[1016];
} HeapShareImage;

/* A stretch of memory as the system maps it ("[heap]", "MALLOC_TINY", ""). */
typedef struct {
    uint64_t lo, hi;
    char name[48];
} HeapShareRegion;

typedef struct {
    uint64_t magic;
    uint32_t pid, ended; /* (ended: it left through exit) */
    uint64_t now;        /* ms since it began, at its last allocation or free */
    uint64_t made, freed, bytes, most;
    uint64_t missed;     /* blocks held that there was no record left for */
    uint32_t blocks, sites, frames, images;
    uint32_t regions, regions_turn; /* (the turn: odd while they are being written) */
    char allocator[32], program[256];
} HeapShareHead;

#define HEAPSHARE_AT_SITES 4096ull
#define HEAPSHARE_AT_FRAMES (HEAPSHARE_AT_SITES + sizeof(HeapShareSite) * HEAPSHARE_SITES)
#define HEAPSHARE_AT_IMAGES (HEAPSHARE_AT_FRAMES + sizeof(HeapShareFrame) * HEAPSHARE_FRAMES)
#define HEAPSHARE_AT_REGIONS (HEAPSHARE_AT_IMAGES + sizeof(HeapShareImage) * HEAPSHARE_IMAGES)
#define HEAPSHARE_AT_BLOCKS (HEAPSHARE_AT_REGIONS + sizeof(HeapShareRegion) * HEAPSHARE_REGIONS)
#define HEAPSHARE_BYTES (HEAPSHARE_AT_BLOCKS + sizeof(HeapShareBlock) * HEAPSHARE_BLOCKS)

static inline uint32_t heapshare_check(uint64_t addr, uint64_t size, uint32_t spare, uint32_t site, uint32_t born) {
    uint64_t h = (addr ^ (size << 20) ^ (size >> 44)) * 0x9E3779B97F4A7C15ull;
    h ^= ((uint64_t)spare << 32 | site) * 0xC2B2AE3D27D4EB4Full;
    h ^= (uint64_t)born * 0x165667B19E3779F9ull;
    return (uint32_t)(h >> 32) ^ (uint32_t)h;
}

#endif

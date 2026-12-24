// A board's heap as a debugger sees it, for QEMU (tests/drive/heapmap.py):
// a first-fit allocator of its own that keeps its blocks under the names and
// in the shapes of FreeRTOS's heap_4.c, or, built with LIBC, of picolibc's
// malloc.c. main breaks the heap up (eighty blocks of 100 bytes, every other
// one freed) and then loses a block of 120 bytes a round (leak), beside a
// buffer that each round takes and gives back. Built with LIVE it goes on by
// itself, a round every so many turns of a loop; else a debugger's stops at
// round_done pace it.
typedef unsigned int u32;
#if defined __arm__
extern u32 _estack, _sbss, _ebss;
void reset(void);
__attribute__((section(".vectors"), used)) void (*const vectors[])(void) = {(void (*)(void))&_estack, reset};
#endif

typedef __SIZE_TYPE__ size_t;
#define ROOM 12288

#if !defined LIBC
typedef struct A_BLOCK_LINK {
    struct A_BLOCK_LINK *pxNextFreeBlock;
    size_t xBlockSize;
} BlockLink_t;
static __attribute__((aligned(8))) unsigned char ucHeap[ROOM];
static BlockLink_t xStart, *pxEnd;
static size_t xFreeBytesRemaining, xMinimumEverFreeBytesRemaining, xNumberOfSuccessfulAllocations, xNumberOfSuccessfulFrees;
#define HELD ((size_t)1 << (sizeof(size_t) * 8 - 1))

static void *take(size_t want) {
    if (!pxEnd) {
        BlockLink_t *first = (BlockLink_t *)ucHeap;
        pxEnd = (BlockLink_t *)(ucHeap + ROOM - sizeof(BlockLink_t));
        first->xBlockSize = ROOM - sizeof(BlockLink_t), first->pxNextFreeBlock = pxEnd;
        xStart.pxNextFreeBlock = first;
        xFreeBytesRemaining = xMinimumEverFreeBytesRemaining = first->xBlockSize;
    }
    want = (want + sizeof(BlockLink_t) + 7) & ~(size_t)7;
    for (BlockLink_t *was = &xStart, *b = xStart.pxNextFreeBlock; b && b != pxEnd; was = b, b = b->pxNextFreeBlock) {
        if (b->xBlockSize < want) continue;
        if (b->xBlockSize - want > 2 * sizeof(BlockLink_t)) {
            BlockLink_t *rest = (BlockLink_t *)((unsigned char *)b + want);
            rest->xBlockSize = b->xBlockSize - want, rest->pxNextFreeBlock = b->pxNextFreeBlock;
            b->xBlockSize = want, b->pxNextFreeBlock = rest;
        }
        was->pxNextFreeBlock = b->pxNextFreeBlock;
        xFreeBytesRemaining -= b->xBlockSize;
        if (xFreeBytesRemaining < xMinimumEverFreeBytesRemaining) xMinimumEverFreeBytesRemaining = xFreeBytesRemaining;
        b->xBlockSize |= HELD, b->pxNextFreeBlock = 0, ++xNumberOfSuccessfulAllocations;
        return b + 1;
    }
    return 0;
}

static void give(void *p) {
    BlockLink_t *b = (BlockLink_t *)p - 1, *was = &xStart;
    b->xBlockSize &= ~HELD, xFreeBytesRemaining += b->xBlockSize, ++xNumberOfSuccessfulFrees;
    while (was->pxNextFreeBlock < b) was = was->pxNextFreeBlock;
    b->pxNextFreeBlock = was->pxNextFreeBlock, was->pxNextFreeBlock = b;
    if ((unsigned char *)b + b->xBlockSize == (unsigned char *)b->pxNextFreeBlock && b->pxNextFreeBlock != pxEnd)
        b->xBlockSize += b->pxNextFreeBlock->xBlockSize, b->pxNextFreeBlock = b->pxNextFreeBlock->pxNextFreeBlock;
    if (was != &xStart && (unsigned char *)was + was->xBlockSize == (unsigned char *)b)
        was->xBlockSize += b->xBlockSize, was->pxNextFreeBlock = b->pxNextFreeBlock;
}
#else
typedef struct {
    size_t head;  // (its size, and 1 while it is free)
    void *next;   // (free: where the next free one's own `next` is)
} chunk_t;
static __attribute__((aligned(16))) unsigned char room[ROOM];
void *__malloc_free_list, *__malloc_sbrk_start, *__malloc_sbrk_top;

static void *take(size_t want) {
    // (The block begins past the head, at a multiple of twice a pointer.)
    want = (want + sizeof(size_t) + 2 * sizeof(size_t) - 1) & ~(2 * sizeof(size_t) - 1);
    for (void **was = &__malloc_free_list; *was; was = (void **)*was) {
        chunk_t *c = (chunk_t *)((unsigned char *)*was - sizeof(size_t));
        const size_t size = c->head & ~(size_t)1;
        if (size < want) continue;
        if (size - want >= 4 * sizeof(size_t)) {
            chunk_t *rest = (chunk_t *)((unsigned char *)c + want);
            rest->head = (size - want) | 1, rest->next = c->next;
            c->head = want, *was = &rest->next;
        } else {
            c->head = size, *was = c->next;
        }
        return &c->next;
    }
    if (!__malloc_sbrk_start) __malloc_sbrk_start = __malloc_sbrk_top = room + sizeof(size_t);
    if ((unsigned char *)__malloc_sbrk_top + want > room + ROOM) return 0;
    chunk_t *c = (chunk_t *)__malloc_sbrk_top;
    __malloc_sbrk_top = (unsigned char *)__malloc_sbrk_top + want;
    c->head = want;
    return &c->next;
}

static void give(void *p) {
    chunk_t *c = (chunk_t *)((unsigned char *)p - sizeof(size_t));
    void **was = &__malloc_free_list;
    while (*was && *was < p) was = (void **)*was;
    c->head |= 1, c->next = *was, *was = p;
}
#endif

volatile u32 rounds;
static void *kept[80];

__attribute__((noinline)) void round_done(void) { ++rounds; }
__attribute__((noinline)) static void *leak(void) { return take(120); }

int main(void) {
    for (int i = 0; i < 80; ++i) kept[i] = take(100);
    for (int i = 0; i < 80; i += 2) give(kept[i]), kept[i] = 0;
    for (;;) {
        void *buffer = take(400);
#if defined LIVE
        for (volatile u32 i = 0; i < 60000000; ++i) {}
#endif
        if (rounds < 20) leak();
        give(buffer);
        round_done();
    }
}

#if defined __arm__
void reset(void) {
    for (u32 *p = &_sbss; p < &_ebss; ++p) *p = 0;
    main();
}
#else  // (QEMU's memory begins as zeros)
__attribute__((naked, section(".start"))) void _start(void) { __asm__("la sp, _estack\n j main"); }
#endif

// The live heap map's side in the program (blit_heapmap.c), called by the
// allocator's hooks (blit_alloc.c).
#pragma once
#include <stddef.h>

// Whether the program's blocks are being kept: BLIT_HEAP_DIR names a folder
// that a file could be made in.
__attribute__((visibility("hidden"))) int blit_heapmap_start(void);
// A block handed out (`p` null: none was), and one about to be freed.
__attribute__((visibility("hidden"))) void blit_heapmap_note(void* p, size_t size);
__attribute__((visibility("hidden"))) void blit_heapmap_forget(void* p);
// The program is leaving: what it holds now is what it never freed.
__attribute__((visibility("hidden"))) void blit_heapmap_end(void);

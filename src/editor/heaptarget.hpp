#pragma once
// A board's heap read through the debugger (heaptarget.cpp), as a HeapView
// (heapmap.hpp): each block its allocator has, held or free, by walking the
// headers it keeps in the memory itself. An allocator is a row of
// heap_allocators(): how to tell that the firmware has it, and the walk.
// A firmware can have several (FreeRTOS's and the C library's): each one's
// arenas are on the map.
//
// It reads as the Kernel tab does (core/rtos.hpp): the structures' layout
// asked of gdb once, then memory through a cache that says what it lacks,
// the walk run again until it wants nothing more; the same while the board
// runs, through the live watch's connection. Nothing is added to the
// firmware, so who allocated a block is not known: blocks are grouped by
// size, but for those that are a task's stack, its control block or a
// queue, which the kernel's own lists name.
#include <functional>
#include <span>
#include <string>
#include <string_view>

#include "common.hpp"
#include "heapmap.hpp"
#include "rtos.hpp"

namespace blit {

struct HeapWalk;  // (heaptarget.cpp)
struct HeapAllocator {
    const char* name;
    const char* signs;  // symbols a firmware with it has at least one of, a space between
    bool (*there)(const RtosLayout& layout);
    void (*walk)(HeapWalk& w);
};
std::span<const HeapAllocator> heap_allocators();

// The gdb command whose answer RtosLayout::read adds the allocators'
// structures from, beside rtos_layout_command's.
std::string heap_layout_command();
bool heap_known(const RtosLayout& layout);
// Whether a firmware may have one of them, by its symbols' names.
bool heap_in(const std::function<bool(std::string_view)>& has);

// One pass over every allocator's blocks: what memory does not hold yet is
// wanted of it (memory.wanted()). False while something is; `v->broken`
// when a chain of blocks leads nowhere: on a board stopped, its headers have
// been written over; on one that runs, it changed as it was read.
bool heap_target_walk(const RtosLayout& layout, RtosMemory& memory, HeapView* v);

// The same, read while the board runs: a walk that changed under it is tried
// again, and what it says when it never held still is left to the reader.
class HeapLive {
public:
    explicit HeapLive(RtosLayout layout) : layout_(std::move(layout)) {}
    bool pass(const RtosRead& read, HeapView* v, std::string* why);

private:
    RtosLayout layout_;
    RtosMemory memory_;
};

}  // namespace blit

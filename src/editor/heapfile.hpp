#pragma once
// The live heap map's file read (heapfile.cpp): what a program run with
// blit's allocator keeps of its heap as it runs (src/base/heapshare.h), as
// a HeapView (heapmap.hpp): the system's mappings made into the allocator's
// arenas, and each call stack into the line of the program that holds the
// block. Read while it is written: a record caught half changed is left out.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "heapmap.hpp"
#include "heapshare.h"
#include "profile.hpp"

namespace blit {

struct HeapRaw {
    HeapShareHead head{};
    std::vector<HeapShareBlock> blocks;  // (those in use and whole)
    std::vector<HeapShareSite> sites;
    std::vector<HeapShareFrame> frames;
    std::vector<HeapShareImage> images;
    std::vector<HeapShareRegion> regions;
};

// The file as it is now; false (why) when it is not one, or not begun yet.
bool heap_file_read(const std::string& path, HeapRaw* out, std::string* why);
// Its first part alone: whose it is, and what it holds.
bool heap_file_head(const std::string& path, HeapShareHead* out, std::string* why);
// The heap files in a folder, one for each process that was run.
std::vector<std::string> heap_files(const std::string& dir);

// What names the frames from `from` on (addresses_named_inlined's text).
std::string heap_frames_text(const HeapRaw& raw, size_t from);
using HeapNames = std::unordered_map<u64, std::vector<AllocName>>;
// The frame of a stack (innermost first) that holds the block, as a reader
// of the program would say it: the innermost with a source line of its own,
// not the allocator's or a system library's.
size_t heap_holder(const std::vector<HeapPlace>& stack, const std::vector<bool>& system);

HeapView heap_file_view(const HeapRaw& raw, const HeapNames& names);

}  // namespace blit

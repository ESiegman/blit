#pragma once
// The disk use of a folder ("Show the disk use"): every file and folder
// under it with the room it takes on the disk, each folder's the sum of
// what is in it, as a tree, and a folder's children laid out as a
// squarified treemap (squarify.hpp). The walk reads the disk (off the main
// thread, stopped when asked); the tree's sums and the treemap are pure.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct DiskNode {
    std::string name;
    u64 own = 0;   // the room its own blocks take (a file's; a folder's list of names)
    u64 size = 0;  // with what is under it (disk_sum)
    u64 files = 0; // files under it (a file: 1)
    u32 parent = 0;
    std::vector<u32> kids;
    bool dir = false;
};

struct DiskTree {
    std::vector<DiskNode> nodes;  // (0 the root)
    std::string root;             // the folder, in full
    u64 unread = 0;               // folders that could not be read
    bool cut = false;             // stopped at kMost nodes
    static constexpr size_t kMost = 4'000'000;
    DiskTree();
    u32 add(u32 parent, std::string name, bool dir, u64 own);
    // A node's path from the root ("src/app"), and in full.
    std::string rel(u32 n) const;
    std::string path(u32 n) const;
    // The folder at a path from the root; where it is gone, the nearest above it.
    u32 folder_at(std::string_view rel) const;
    // A file or folder taken out (it is gone from the disk): of its folder's
    // children and of every sum above it. The other nodes keep their numbers.
    void take_out(u32 n);
};

// What a folder's walk saw: a file or folder by its path from the root.
struct DiskEntry {
    std::string rel;  // "src/app/app.cpp"
    u64 own = 0;
    bool dir = false;
};
// The tree of those (folders made as the paths need them), summed.
DiskTree disk_tree(std::string root, const std::vector<DiskEntry>& entries);
// Each folder's size and files the sum of its children's and its own;
// each one's children largest first (by name between equals).
void disk_sum(DiskTree* t);

// The folder walked, its symbolic links not followed (each counted as
// itself) and other disks mounted in it passed over; hard links counted
// once. Stops, false, when `stop` is asked; false with why when the root
// cannot be read.
bool disk_scan(const std::string& root, std::stop_token stop, DiskTree* out, std::string* why);

// A node's children as a treemap in the box at x, y (w x h), and theirs
// inside each folder's box, `depth` levels down (`pad` round the inside
// boxes, `top` above them for the folder's name). Past `most` children
// the rest are one box, node kRest.
struct DiskBox {
    static constexpr u32 kRest = ~0u;
    u32 node = 0;
    u32 parent = 0;  // (whose children these are: kRest's, for its count)
    u64 size = 0;
    float x = 0, y = 0, w = 0, h = 0;
    int level = 1;
};
std::vector<DiskBox> disk_treemap(const DiskTree& t, u32 node, float x, float y, float w, float h, int depth, float pad, float top, size_t most = 400);

}  // namespace blit

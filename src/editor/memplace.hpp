#pragma once
// Which memory node each allocation of a program landed on, and its moves:
// what blit's allocation sampler wrote when it asked the kernel for the node
// of each sampled block's pages while the program ran (src/alloc/blit_alloc.c,
// BLIT_ALLOC_PLACE_MS), by the line that allocated it. A page lands on a node
// when it is first touched, by the thread that touches it; the kernel, or the
// program, may move it later. Pure: text in, data out.
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

struct AllocName;  // (profile.hpp)

struct MemNode {  // one of the machine's
    int id = 0;
    std::string cpus;       // "0-15"
    u64 memory = 0;         // bytes
    std::string distances;  // to each node, as the firmware says ("10 21")
};
struct MemPlaceBlock {  // a sampled allocation
    size_t site = 0;
    u64 size = 0, weight = 0;       // its bytes; those it stands for
    int ran = -1;                   // the node of the thread that allocated it (-1: not known)
    int pages = 0, untouched = 0, unread = 0;  // those looked at
    std::map<int, int> landed, now; // pages by node: when first seen, and at the last
    int moved = 0;                  // times one of them did
    bool held = false;              // still, at the end
};
struct MemPlaceSite {
    std::string function, file, module;
    u32 line = 0;
    u64 blocks = 0;
    double bytes = 0, untouched = 0;  // (as the sampled ones stand for)
    double away = 0;                  // of those that landed, on another node than their thread's
    std::map<int, double> landed;
};
struct MemPlaceMove {
    size_t site = 0;
    double at = 0;  // s from the start
    int from = 0, to = 0;
    double bytes = 0;
};
struct MemPlaces {
    std::vector<MemPlaceSite> sites;    // the largest first
    std::vector<MemPlaceBlock> blocks;  // as they were sampled
    std::vector<MemPlaceMove> moves;    // in order, those of a site at one time together
    std::vector<MemNode> nodes;
    double seconds = 0, every = 0;
    u64 allocated = 0, count = 0;
    bool balancing = false;             // the kernel moves pages to those who use them
    std::string error;
    std::map<int, double> landed() const;
};

// Runs a program (a shell word, its arguments shell words) with the sampler
// given to it, `env` "NAME=value"s, and prints the machine's nodes and what it wrote.
std::string mem_place_script(const std::string& library, const std::string& program, const std::string& args, const std::vector<std::string>& env, int every_ms);
// The sampler's own part of that text, for its addresses to be named (addresses_named).
std::string_view mem_place_log(std::string_view text);
MemPlaces mem_places(std::string_view text, const std::unordered_map<u64, AllocName>& names);

std::string mem_place_said(const MemPlaces& m);  // in a line
std::string mem_place_markdown(const MemPlaces& m, const std::string& program);

}  // namespace blit

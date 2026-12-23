#pragma once
// How full a program's memory regions are after a build: from the linker's
// map (sizemap.hpp: GNU ld's or LLD's), and from what the linker said in
// the build's output (its memory table, a region that overflowed: then
// there may be no map, and there is no program). Those too full, in words,
// each at its region's line in the linker script.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SizeTree;

struct RegionUse {
    std::string name;
    u64 origin = 0, length = 0;  // (length 0: not known)
    u64 used = 0;
    u64 room = 0;  // of that, what only keeps room (a heap, a stack): no code or data fills it
    u64 over = 0;  // it is this much too small
    std::string file;  // its line in the linker script ("" not found)
    u32 line = 0;
};
std::vector<RegionUse> regions_of_map(const SizeTree& t);
// A map's that lists none, by the linker script's text (none: something in it is in none of the script's).
std::vector<RegionUse> regions_of_script(const SizeTree& t, std::string_view script);
std::vector<RegionUse> regions_of_output(std::string_view log);
// The map's, with what the output says besides.
std::vector<RegionUse> regions_joined(std::vector<RegionUse> map, const std::vector<RegionUse>& output);

struct RegionWarning {
    u8 severity = 1;  // 1 it overflowed, 2 it is `full` percent full or more
    std::string name, text, file;
    u32 line = 0;
};
std::vector<RegionWarning> region_warnings(const std::vector<RegionUse>& regions, int full);

// A project's, read from its files (a worker's call): the newest map beside
// the program, else under the root, changed at `since` (seconds since 1970)
// or later (0: whenever); with the output's, and the scripts' lines.
struct RegionRead {
    std::vector<RegionUse> regions;
    std::string map;  // ("" none)
};
RegionRead regions_read(const std::string& root, const std::string& elf, std::string_view log, i64 since, std::stop_token stop);

}  // namespace blit

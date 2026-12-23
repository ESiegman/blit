#pragma once
// Which source file added each byte of a program's debug information: what
// each unit points at in the sections they share (its strings, line table,
// lists of ranges and places), gathered as the entries are read
// (debuginfo.cpp), then each section cut between them. Pure.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "debuginfo.hpp"
#include "dwarf.hpp"

namespace blit {

struct DebugUses {
    struct At {
        u64 at;
        u32 unit;
    };
    std::vector<At> str, line_str, abbrev, line, str_offsets, addr, ranges, rnglists, loc, loclists, macro, macinfo;
};

// A section (by its name without a format's own marks: "debug_str") cut
// into who added what. `units`: each unit's place in .debug_info, by its
// number; `at_code`: whose code is at an address.
struct DebugShare {
    const dwarf::Reader& r;
    DebugUses& uses;  // (put in order as they are needed)
    const std::vector<dwarf::Head>& heads;
    const std::vector<DebugUnit>& units;
    std::function<u32(u64)> at_code;
    u32 address_size = 8;
};
std::vector<DebugSpan> debug_spans(const DebugShare& s, std::string_view name, std::string_view bytes, u64 addr);
// The strings and lists a macro table points at, added to the uses. (Before
// the strings' section is cut.)
void debug_macros(DebugShare& s, std::string_view bytes);

}  // namespace blit

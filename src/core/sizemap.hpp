#pragma once
// Where a firmware's bytes are (milestone 18's size view, the embedded
// design's E11): the linker's map read natively, GNU ld's (its memory
// configuration, the memory map's output and input sections with the
// object or archive member each came from and the symbols in them, the
// discarded input sections, and why each archive member was pulled in)
// or LLD's (VMA LMA Size Align Out In Symbol), or a Mach-O program's as
// Apple's ld and LLD write it, else the ELF's sections and symbols alone; made into a tree: memory region, output section, object
// (or archive member), input section, symbol. A section loaded from one
// region and run in another (.data) is in both: in the one it runs in, and
// as its load copy in the one it is stored in.
//
// Then: two trees compared (each node's size before and now, by its path
// of names), and a node's children laid out as a squarified treemap.
// Knows no window, so the agent can carry it.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class Elf;
struct FeedMetric;

struct SizeNode {
    enum Kind : u8 { kRoot, kRegion, kSection, kObject, kInput, kSymbol, kFill, kDiscarded, kLoadCopy };
    std::string name;
    u64 size = 0, addr = 0;
    Kind kind = kRoot;
    u32 parent = 0;
    std::vector<u32> kids;
    std::string why;  // an archive member's: the file and symbol that pulled it in ("main.o (printf)")
    i64 before = -1;  // compared with an earlier build: its size then (-1: it was not there)
};

struct SizeRegion {
    std::string name;
    u64 origin = 0, length = 0, used = 0;
};

struct SizeTree {
    std::vector<SizeNode> nodes;  // (0 the root)
    std::vector<SizeRegion> regions;
    std::string from;  // "GNU ld map", "LLD map", "Mach-O linker map", "ELF"
    // A node's path of names from the root ("FLASH/.text/main.o/.text.main").
    std::string path(u32 n) const;
    u32 add(u32 parent, SizeNode n);
};

// A map's text read (GNU ld's, LLD's or Apple's ld's, told apart by their first lines);
// the ELF, where there is one, says which sections take no room where they
// are loaded from (NOBITS: .bss, .noinit) and adds the symbols' sizes.
// False, with why, for neither.
bool size_from_map(std::string_view map, const Elf* elf, SizeTree* out, std::string* why);
// The program it says it is the map of, as the linker was told to write it ("": it does not say).
std::string_view size_map_program(std::string_view map);
// The ELF alone: its allocated sections, each with its symbols, by section;
// segments' load addresses for what is stored apart.
bool size_from_elf(const Elf& elf, SizeTree* out, std::string* why);

// `now` given `before`'s sizes, node by node (by path); nodes that went
// are added with size 0. Then the root's children and theirs sorted.
void size_compare(SizeTree* now, const SizeTree& before);

// Each node's children sorted: by size (largest first; with a comparison,
// by growth, largest first) or by name.
void size_sort(SizeTree* t, bool by_name, bool by_growth);

// The squarified treemap of a node's children (and theirs, `depth` levels
// down) in a w x h box: a box each, with its level from 1.
struct SizeBox {
    u32 node = 0;
    float x = 0, y = 0, w = 0, h = 0;
    int level = 1;
};
std::vector<SizeBox> size_treemap(const SizeTree& t, u32 node, float w, float h, int depth);

// Its numbers as the Recent Runs feed keeps them at the commit
// (runfeed.hpp): each memory region's bytes used ("size: FLASH"), or, with
// no regions (an ELF read alone), the whole ("size: total"), in bytes.
std::vector<FeedMetric> size_metrics(const SizeTree& t);

}  // namespace blit

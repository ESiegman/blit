#pragma once
// A chip's memory map as text (a .memmap file): its regions, what goes in
// each, and what else its linker script says. Read, laid out (where each
// thing goes, the overlaps and the gaps), written as a GNU ld script and a C
// header, and read back from an existing script (memmapld.cpp). Drawn by
// memmapdraw.cpp; the commands are appmemmap.cpp's. A line each:
//
//   memmap "Sensor board"                    its title (or none)
//   target riscv                             a row of memmap_targets() (or none)
//   linker board.ld    header board.h        the files written (else its own name's)
//   prefix SOC_                              what the header's macros start with (else MEM_)
//   stack_size = 4K                          a number with a name
//   region FLASH rx at 0x20400000 size 512K "SPI flash"
//   device UART0 at 0x10013000 size 4K       in the picture and the header only
//   section .text in FLASH size 96K
//   section .data in RAM from FLASH          (> RAM AT> FLASH)
//   section .stack in RAM size stack_size
//   section .fast in RAM at 0x80002000 align 16 keep { ...ld's own lines... }
//   script ENTRY(_start)                     ld's own statement, or script { ... }
//   # a comment
//   says 2 "text"                            said under the picture (1 an error, 2 a warning),
//   says                                     and with either, none of the map's own checks: a map
//                                            another feature draws (flashlayout.cpp) says its own
//
// Sections are in the order they are linked in. A section without { } takes
// the input sections its name says. Numbers are ld's: 0x.., 64K, 1M,
// ORIGIN(RAM) + LENGTH(RAM) - 4K. Pure: text in, data out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

struct MemMapValue {
    std::string text;    // as written ("": not given)
    bool known = false;  // (v is it)
    u64 v = 0;
};

struct MemItem {
    enum Kind : u8 { kRegion, kDevice, kSection, kConst, kScript, kComment };
    u8 kind = kRegion;
    std::string name;
    MemMapValue at, size, align;  // (a constant's value: size)
    std::string attrs;         // a region's: rwx
    std::string region, load;  // a section's: where it is, where it is loaded from
    std::string type;          // a section's, NOLOAD or another of ld's
    std::string head, tail;    // a section's: ld's words before its { and after its region, kept as they are
    std::string body;          // its lines, or a script's statement
    std::string note;
    bool has_body = false, keep = false, reserve = false;
    u32 line = 0, last = 0;  // its lines (from 1)
    u32 at_byte = 0, end_byte = 0;  // its bytes, whole lines (its last newline with it)
};

struct MemProblem {
    u32 line = 0;
    u8 severity = 1;  // 1 an error, 2 a warning
    std::string text;
};

struct MemMap {
    std::string title, target, linker, header, prefix;
    std::vector<MemItem> items;
    std::vector<MemProblem> problems;  // (what could not be read)
    std::vector<MemProblem> says;      // (`says`, line 0)
    bool says_own = false;             // (there is one)
};

// What differs from one processor to another, a row each: a new one is a row.
struct MemTarget {
    struct Body {
        std::string_view section, lines;
    };
    std::string_view name, label;
    std::string_view arch;  // OUTPUT_ARCH's
    std::vector<Body> bodies;  // sections it fills in its own way
    std::string_view starter;  // a new map's lines
};
const std::vector<MemTarget>& memmap_targets();
const MemTarget* memmap_target(std::string_view name);
// A new map for it: two regions, the usual sections, a stack at the end of RAM.
std::string memmap_starter(const MemTarget& t, const std::string& title);

MemMap memmap_parse(std::string_view text);
std::string memmap_text(const MemMap& m);
// One item as its line or lines (with the last newline).
std::string memmap_line(const MemItem& it);
// Each value worked out from the others (memmap_parse does; for a map made otherwise).
void memmap_evaluate(MemMap* m);
// The region a name is (through REGION_ALIAS): its item, or -1.
int memmap_region(const MemMap& m, std::string_view name);
// Where an ld expression at the start of `text` ends (0: there is none).
size_t ld_expression(std::string_view text);

// ---- laid out

// A stretch of a region, or of the address space, from its lowest address up.
struct MemSpan {
    enum Kind : u8 { kItem, kFree, kOverlap, kPast };  // kPast: what does not fit, past the region's end
    u8 kind = kItem;
    int item = -1, other = -1;  // the section or region (an overlap: the two)
    bool copy = false;          // the copy a section is loaded from
    bool placed = false;        // lo is known
    bool sized = false;         // hi - lo is known (free, not sized: at most that much)
    u64 lo = 0, hi = 0;
};
struct MemPlan {
    struct Region {
        int item = -1;
        std::vector<MemSpan> spans;
        u64 used = 0;       // the sizes that are known
        bool sure = false;  // every size is
    };
    std::vector<MemSpan> space;    // the regions and devices, the gaps between, the overlaps
    std::vector<Region> regions;   // (in the map's order)
    std::vector<MemProblem> problems;  // the map's own, and what does not fit
};
MemPlan memmap_plan(const MemMap& m);

std::string mem_hex(u64 v);
std::string mem_size(u64 v);   // "64K", "1M", "0x1234": as ld reads it
std::string mem_words(u64 v);  // "64K", "1.5M", "300 bytes": to read

// ---- drawn (memmapdraw.cpp)

// The map as a diagram tab's page: each box a node, its line in `path`.
// `source`: the map's own text (of a linker script's: memmap_text's).
struct DiagramPage;
DiagramPage memmap_page(const MemMap& m, const std::string& source, const std::string& path);
// The item a node of that page is (-1: the gaps, the overlaps).
int memmap_node_item(const MemMap& m, const std::string& id);

// ---- written

// `from`: the map's file name, said at the top (memmap_generated finds it
// there: a file that has not that line was not written by blit).
std::string memmap_ld(const MemMap& m, const std::string& from);
std::string memmap_header(const MemMap& m, const std::string& from, const std::string& name);
bool memmap_generated(std::string_view text);

// ---- an existing script read (memmapld.cpp)

// `left`: what could not be kept, each with its line.
MemMap memmap_from_ld(std::string_view text, std::vector<std::string>* left);
// A section's lines as memmap_ld fills them in from its name (for memmapld.cpp).
std::string memmap_body(const MemMap& m, const MemItem& it);
std::string memmap_body_align(const MemItem& it);

// ---- edited, a line at a time

// `line` (as typed) put in after item `after` (-1: after the last of its
// kind); in place of item `item`; the item taken out; it and the next (or
// the one before) of its kind changed over. False, with why: the line cannot be read, or there is none.
bool memmap_add(std::string_view text, const MemMap& m, int after, const std::string& line, TextChange* out, std::string* why);
bool memmap_change(std::string_view text, const MemMap& m, int item, const std::string& line, TextChange* out, std::string* why);
bool memmap_move(std::string_view text, const MemMap& m, int item, int by, TextChange* out);
// An item's first line as it is written, up to its {: what memmap_change puts another in place of.
std::string memmap_head(std::string_view text, const MemItem& it);
// The line a new region is offered as: after the highest one, 64K.
std::string memmap_new_region(const MemMap& m);

}  // namespace blit

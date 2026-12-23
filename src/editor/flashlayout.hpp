#pragma once
// What one flash will hold, as a plan of it: the room kept for each thing
// (a partition, a slot), what is written into it (a bitstream, a bootloader,
// the firmware) and the linker's memory regions that lie in it; what cannot
// work about it (flash_check), and the page that shows it (flash_page: the
// memory map's picture, memmap.hpp). Where a project says these is
// flashfind.hpp's to know, and what each tool's files mean flashparts.hpp's:
// nothing here names a chip, a vendor or a tool. Pure: data in, data out.
#include <string>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

// Room kept in the flash: a partition of a table, a bootloader's slot.
struct FlashSlot {
    std::string name{};
    u64 at = 0, size = 0;  // (from the flash's start)
    std::string what{};    // in words: "app, ota_0"
    bool program = false;  // a program runs from here, or an update of it is written here: from its first byte
    u64 tail = 0;          // bytes at its end that are not a program's (a bootloader's trailer)
    std::string file{};    // who says so, and its line (0: none)
    u32 line = 0;
};

// What is written into it.
struct FlashPiece {
    std::string name{};  // "bootloader", "fw.bin"
    std::string path{};  // the file its bytes are from
    u64 at = 0, size = 0;
    std::string what{};    // in words: "bitstream, Lattice iCE40"
    bool program = false;  // the program the project builds
    bool linked_known = false;
    u64 linked = 0;  // the address it was linked to run from
    std::string file{};
    u32 line = 0;
};

// A memory region of the program's linker script.
struct FlashRegion {
    std::string name;
    u64 origin = 0, length = 0, used = 0;  // (as the processor addresses it)
    std::string file;
    u32 line = 0;
};

struct FlashIssue {
    u8 severity = 1;  // 1 it cannot work, 2 a warning
    std::string text;
    std::string file;
    u32 line = 0;
    std::vector<std::string> of{};  // the pieces and slots it is about, by name
};

// Erase sectors: `count` of `size` bytes from `at`.
struct FlashErase {
    u64 at = 0, size = 0, count = 0;
};

struct FlashLayout {
    std::string name;    // "flash", "mx25r64"
    std::string source;  // what says so, in words: "ESP-IDF's build", "Makefile's iceprog"
    u64 size = 0;        // (0: not known)
    bool mapped = false;
    u64 base = 0;  // where the processor reads it (mapped)
    std::vector<FlashErase> erase;
    bool together = false;  // it is all written as one image: nothing erases what is beside it
    std::vector<FlashSlot> slots;
    std::vector<FlashPiece> pieces;
    std::vector<FlashRegion> regions;
    u64 update = 0;  // the size of the program an update would write (0: not known), and its file
    std::string update_name;
    std::vector<FlashIssue> found;   // what its reader found wrong
    std::vector<std::string> notes;  // what is good to know: what could not be read, or is not built yet
};

// What is wrong with it. `full`: a slot so full (in percent) is warned of (0: none is).
std::vector<FlashIssue> flash_check(const FlashLayout& l, int full);

// The layouts as a diagram tab's page, each drawn on its own, what is wrong
// under it; paths are said from `root`.
DiagramPage flash_page(const std::vector<FlashLayout>& all, int full, const std::string& root);
// One as the memory map's text the picture is drawn from.
std::string flash_memmap(const FlashLayout& l, const std::vector<FlashIssue>& issues);

}  // namespace blit

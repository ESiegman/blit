#pragma once
// What a flash's layout is read from (flashlayout.hpp), each kind a reader
// or a row of a table here:
//   - what a bitstream is, by its first bytes (kBitstreams: a row a family);
//   - partitions as a build writes them: a devicetree's fixed-partitions
//     (Zephyr's zephyr.dts), the nRF Connect SDK's partitions.yml;
//   - the commands that write files at offsets into a flash, in Makefiles,
//     shell scripts, tasks and Tcl (flash_writers: a row a tool).
// Pure: text in, data out. flashfind.cpp reads the files.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "flashlayout.hpp"

namespace blit {

// A number as these tools and files take one: 0x.., decimal, with k or M (KB, MB) after it.
bool flash_number(std::string_view text, u64* out);

struct Bitstream {
    std::string_view family;  // "Lattice iCE40"; "" not a bitstream known here
    std::string part;         // what its header says it is for
    u64 header = 0;           // bytes at its start that are not written into the flash
};
Bitstream bitstream_of(std::string_view bytes);

// The flashes with partitions a devicetree describes: each device's size,
// address, erase size and slots. `file`: its path, for the slots.
std::vector<FlashLayout> flash_from_devicetree(std::string_view dts, const std::string& file);
// The nRF Connect SDK partition manager's (partitions.yml): a layout a
// region ("flash_primary", "external_flash"); those a span holds are left to
// it, but for the program's own (`app`).
std::vector<FlashLayout> flash_from_partitions_yml(std::string_view yml, const std::string& file);

// A file one of the tools writes into a flash.
struct FlashWrite {
    std::string tool;    // its row's name
    std::string file;    // as written
    std::string at;      // where to ("" the start)
    u64 offset = 0;
    bool known = true;   // (false: a variable in it blit cannot work out)
    u32 line = 0;
    u64 flash_size = 0;  // what the command says of the flash (0: nothing)
    u64 erase = 0;       // the sectors it erases
    bool follows = false;   // it goes right after the one before it
    bool down = false;      // `offset` is its last byte's place, not its first's
    bool together = false;  // several files made into one image
};
// What the tool is run as, and what its words are.
struct FlashWriter {
    std::string_view name;  // the program's (a version or a suffix after it: "esptool.py")
    enum Form : u8 {
        kOffset,  // OPTIONS FILE, with the offset an option's
        kPairs,   // COMMAND ADDRESS FILE ADDRESS FILE...
        kAfter,   // COMMAND FILE ADDRESS
        kNamed,   // the file an option's too
    } form;
    std::string_view command;  // the word that writes (kPairs, kAfter), "|" between several; "" none
    std::string_view offset;   // the options with the offset, "|" between
    std::string_view file;     // kNamed's, with the file
    std::string_view takes;    // the other options that take a word
    std::string_view not_flash;  // those that make it write something else, or nothing
    std::string_view needs;      // those it writes the flash with only (one of them); "" always
    u64 erase;                   // the sectors it erases (0: not known)
    std::string_view erase_option;  // the option that says so, in KB
};
const std::vector<FlashWriter>& flash_writers();
// Those in a Makefile (its variables put in, $< and $^ the rule's), a shell
// script or one command; or a Tcl script (Vivado's write_cfgmem).
std::vector<FlashWrite> flash_writes(std::string_view text, bool make);
std::vector<FlashWrite> flash_writes_tcl(std::string_view text);

}  // namespace blit

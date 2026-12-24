#pragma once
// A system of blocks (sysblocks.hpp) made into hardware: from the masters,
// the slaves and their addresses that a .blocks file has,
//   - an interconnect for each bus (axi/crossbar.v and axi/lite.v, with the
//     system's widths, addresses and who reaches whom),
//   - a wrapper for each block's module, so that every one has the bus by
//     the same names: its signals found whatever they are called, those it
//     leaves out given, its clock and its reset (of either level) wired,
//   - the module that holds them all, whose ports are the external blocks'
//     and whatever is not wired,
//   - and a C header with each slave's address and its registers.
// Plain Verilog-2001, for any simulator and synthesis tool. What a kind of
// bus is made of is a table (kSignals); a module's ports come from the
// design's index, in any language it reads. Nothing is made of a system
// that is wrong: each mistake has its line. Pure: text in, texts out.
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "hdlindex.hpp"

namespace blit {

struct ComposeNote {
    u32 line = 0;  // (in the .blocks file, from 1)
    std::string text;
};

struct ComposeFile {
    std::string name, text;
};

struct ComposeAsk {
    std::string_view text;     // the .blocks file's,
    std::string file;          // and its name ("sensor.blocks": the system is "sensor")
    const HdlIndex* index = nullptr;
    std::string made_in;       // the folder it is written in: modules there are an earlier one's
    std::function<std::optional<std::string>(const std::string& path)> read;  // a register map, named as the file does
};

struct Composed {
    std::string name;                   // the top module
    std::vector<ComposeNote> mistakes;  // none: `files` are there
    std::vector<ComposeNote> notes;     // what one would want to know all the same
    std::vector<ComposeFile> files;     // NAME.v, NAME_axi.v (a system with a bus), NAME.h (with a slave)
    std::vector<std::string> modules;   // the design's own that it is made of
    u32 masters = 0, slaves = 0;
};
Composed axi_compose(const ComposeAsk& ask);

// The folder beside a .blocks file that its system goes in ("rtl/sensor_hdl"),
// and whether a file there is one blit wrote.
std::string compose_folder(std::string_view blocks_path);
bool compose_wrote(std::string_view text);

// The system's file list (NAME.f): the sources its modules need, then its own.
std::string compose_list(const Composed& c, const std::string& file, const std::vector<std::string>& incdirs, const std::vector<std::string>& defines, const std::vector<std::string>& sources);

}  // namespace blit

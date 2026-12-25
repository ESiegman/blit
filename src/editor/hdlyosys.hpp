#pragma once
// How yosys reads a design's sources, for the schematic, the state
// machines and the drivers and loads through the design: VHDL through
// GHDL's plugin (ghdl-yosys-plugin: `ghdl --std=08 a.vhd b.vhd -e top`),
// Verilog and SystemVerilog with read_slang where the yosys there has it,
// else its own read_verilog -sv.
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "engine.hpp"

namespace blit {

// A word as yosys's command line (-p) reads it back as one: as it is where
// it is plain, else in double quotes. None where yosys has no way to write
// it: its quotes have no escape, so a word with a quote or a new line in it
// would end early and what follows be read as commands.
std::optional<std::string> yosys_word(const std::string& s);

// yosys's commands that read these sources and work out the hierarchy under
// `top` (""  the top yosys finds), each ended with "; " (what follows is the
// caller's). None, and why, where a name cannot be written in them.
std::optional<std::string> hdl_yosys_read(const std::vector<std::string>& files, const std::vector<std::string>& incdirs, const std::vector<std::string>& defines,
                                          const std::string& top, bool slang, std::string* why);

// Whether any of them is VHDL.
bool hdl_has_vhdl(const std::vector<std::string>& files);

// Whether the yosys that `run` runs reads VHDL: 2 with its GHDL plugin
// loaded (`-m ghdl`), 1 with GHDL built in, 0 not (`why` says why), -1
// no yosys at all.
using YosysRun = std::function<EngineExit(const std::vector<std::string>& argv, std::string* out, std::string* err)>;
int yosys_ghdl(const YosysRun& run, const std::string& host, std::string* why);
std::string yosys_no_ghdl(const std::string& host);  // (why, when it is 0)

}  // namespace blit

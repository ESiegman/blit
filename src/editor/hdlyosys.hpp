#pragma once
// How yosys reads a design's sources, for the schematic, the state
// machines and the drivers and loads through the design: VHDL through
// GHDL's plugin (ghdl-yosys-plugin: `ghdl --std=08 a.vhd b.vhd -e top`),
// Verilog and SystemVerilog with read_slang where the yosys there has it,
// else its own read_verilog -sv.
#include <functional>
#include <string>
#include <vector>

#include "engine.hpp"

namespace blit {

// yosys's commands that read these sources, each ended with "; " (the
// hierarchy and what follows are the caller's).
std::string hdl_yosys_read(const std::vector<std::string>& files, const std::vector<std::string>& incdirs, const std::vector<std::string>& defines, const std::string& top,
                           bool slang);

// Whether any of them is VHDL.
bool hdl_has_vhdl(const std::vector<std::string>& files);

// Whether the yosys that `run` runs reads VHDL: 2 with its GHDL plugin
// loaded (`-m ghdl`), 1 with GHDL built in, 0 not (`why` says why), -1
// no yosys at all.
using YosysRun = std::function<EngineExit(const std::vector<std::string>& argv, std::string* out, std::string* err)>;
int yosys_ghdl(const YosysRun& run, const std::string& host, std::string* why);
std::string yosys_no_ghdl(const std::string& host);  // (why, when it is 0)

}  // namespace blit

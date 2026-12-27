#pragma once
// yosys run on a design's sources, for every view that asks it for one: the
// schematic, the state machines and the gates, the drivers and loads
// through the design, the clock domains. How it reads them: VHDL through
// GHDL's plugin (ghdl-yosys-plugin: `ghdl --std=08 a.vhd b.vhd -e top`),
// Verilog and SystemVerilog with read_slang where the yosys there has it,
// else its own read_verilog -sv.
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "engine.hpp"
#include "netlist.hpp"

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

// Why a yosys that ended badly did, from all it said: the first error a
// reader of its (GHDL, slang) put at a place in a source, else its own first
// ERROR, with the place it names, else what GHDL's plugin crashed of.
// "": it said nothing of it.
std::string yosys_failed(std::string_view said);
// Whether it crashed (an assertion of its own, a signal), rather than said
// what is wrong with the design.
bool yosys_crashed(int code, std::string_view err);

// A design as yosys is to read it, on the machine its sources are on.
struct YosysDesign {
    std::string host, root;  // (this machine: "") where yosys runs, and the sources' paths are from
    std::vector<std::string> files, incdirs, defines;  // (as that machine names them)
    std::string top;         // ("": the one yosys finds)
};
// The same from its paths as blit names them ("ssh://host/..." another
// machine's): its top as yosys knows it, for GHDL names a VHDL design's
// entities in lower case.
YosysDesign yosys_design(const std::string& root, std::vector<std::string> files, std::vector<std::string> incdirs, std::vector<std::string> defines, std::string top);

// yosys's runs, and what the yosys on each machine can read, which it is
// asked once. Any thread's.
class Yosys {
public:
    // A program run in `root` on `host` until it ends, or `stop` ends it (the tests' own; else engine_say).
    using Run = std::function<EngineSaid(const std::string& host, const std::string& root, std::vector<std::string> argv, const std::stop_token& stop)>;
    explicit Yosys(Run run = {});
    // The design read, then `passes` ("proc; opt -purge") run on it: its
    // netlist (waits: on a worker). False, and why. *own_reader: why its
    // SystemVerilog was read by yosys's own reader ("" it was not): the
    // yosys there has no read_slang, or one that crashes on this design.
    bool netlist(const YosysDesign& d, const std::string& passes, const std::stop_token& stop, Netlist* out, std::string* own_reader, std::string* why);

private:
    enum class Ghdl : u8 { kNone, kBuiltIn, kPlugin };  // (kPlugin: loaded with -m ghdl)
    std::optional<bool> reads_slang(const YosysDesign& d, const std::stop_token& stop, std::string* why);
    std::optional<Ghdl> reads_vhdl(const YosysDesign& d, const std::stop_token& stop, std::string* why);
    // What `help command` says: whether that yosys has the command. None, and why, where it did not run to its end.
    std::optional<bool> has(const YosysDesign& d, const std::string& command, bool plugin, const std::stop_token& stop, std::string* why);
    Run run_;
    std::mutex mu_;
    std::map<std::string, bool> slang_;  // (mu_) by host
    std::map<std::string, Ghdl> ghdl_;   // (mu_) by host, those that read VHDL: another is asked again, for the plugin may be there by then
};

}  // namespace blit

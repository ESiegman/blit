#pragma once
// Testbenches written from a module's ports, in the two frameworks that
// have a shape of their own (tbgen.cpp): cocotb's (a Makefile and a Python
// test, in any simulator cocotb drives, for Verilog and VHDL alike) and
// UVM's (an interface, a package with the item, sequence, driver, monitor,
// scoreboard, agent, environment and test, and the module that runs them).
// Both start from one plan of the module: which ports are its clocks and
// its resets, what else goes in and comes out, and the parameters and
// packages its ports' types are written with. (tbreplay.hpp makes the
// testbench that replays a dump, from the same plan.) Knows no window.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "hdlindex.hpp"

namespace blit {

struct TbReset {
    std::string name;
    bool high = true;  // what holds the module in reset
};

struct TbPlan {
    std::string module;
    bool vhdl = false;
    std::vector<std::string> clocks;
    std::vector<TbReset> resets;
    std::vector<HdlPort> inputs, outputs, inouts;  // (the inputs that are neither a clock nor a reset)
    std::vector<HdlPort> ports;                    // all of them, as declared
    // What a testbench declares before them: the module's own parameters,
    // and the localparams its ports' types are written with.
    std::vector<HdlParam> params;
    std::vector<std::string> imports;  // "bus_pkg::*": what the module's header can see
    std::string interface;             // a port that is a SystemVerilog interface ("" none): nothing outside can drive it by its bits
    // An input whose type is an enumeration the design declares: its values.
    std::vector<std::pair<std::string, std::vector<u64>>> choices;
};
// `source`: the text of the file the module is in.
TbPlan tb_plan(const HdlModule& m, std::string_view source, const HdlIndex& ix);

// The first clock and reset of a module, from what its processes run on,
// else by their names (`low`: the reset holds while it is 0).
bool tb_clock_name(std::string_view name);
bool tb_reset_name(std::string_view name, bool* low);

// The sources a module needs, of the project's: its own, those that declare
// what they name (modules, packages), and those that declare nothing a name
// could lead to (macros, types outside any package). In the order given
// (`ordered`: a file list's), else each after what it needs.
struct TbSource {
    std::string path, text;
};
std::vector<std::string> tb_sources(const std::vector<TbSource>& files, bool ordered, const std::string& module);

// The parameters as a testbench declares them, a line each, their names
// lined up ("    localparam W = 8;\n").
std::string tb_params_text(const TbPlan& p, const std::string& ind);
// A Verilog port's type with nothing of a net left in it: "logic [W-1:0]", "pkg::state_t".
std::string tb_type(const HdlPort& p);

// `text` with each @KEY@ in it replaced.
std::string tb_filled(std::string_view text, const std::vector<std::pair<std::string_view, std::string>>& with);

struct TbFile {
    std::string name, text;
};

// cocotb's: "Makefile" and "test_MODULE.py", for a folder of their own.
// The paths are as that folder's Makefile reads them (from the folder, or
// whole); `sim` is cocotb's name for a simulator ("icarus").
struct TbCocotb {
    std::string sim;
    std::vector<std::string> sources, incdirs, defines;
};
std::vector<TbFile> tb_cocotb(const TbPlan& p, const TbCocotb& with);

// UVM's: "MODULE_if.sv", "MODULE_uvm_pkg.sv" and "MODULE_uvm_tb.sv", whose
// top is MODULE_uvm_tb and test MODULE_test.
std::vector<TbFile> tb_uvm(const TbPlan& p);
// What a simulator (svconfig.hpp's name for it) needs to be told to have
// UVM: its options, and what goes in the file list before the testbench (a
// simulator that comes without the library: $UVM_HOME's).
struct TbUvmTool {
    std::string_view tool;
    std::vector<std::string> options, run_options, list;
};
const TbUvmTool* tb_uvm_tool(std::string_view tool);  // (null: it runs no UVM)

}  // namespace blit

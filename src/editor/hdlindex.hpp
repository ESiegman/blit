#pragma once
// A Verilog/SystemVerilog design's hierarchy, from its sources' text: each
// module (and interface and program) with its file and place, the signals
// it declares, its generate blocks' labels, and its instances of other
// modules. Read without elaborating (no server, no yosys), on a worker,
// from the project's file list's sources. What it serves:
//   - the design hierarchy (from each top, the modules no one instantiates,
//     down through the instances), and
//   - the HDL path map: a hierarchical name as a tool writes one (a dump's
//     top.u_rx.state, Vivado's top/u_rx/state_reg[1], Verilator's
//     TOP.top.gen[3].u, Quartus's top|u_rx) to the place in the source that
//     declares it.
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HdlPlace {
    std::string file;
    u32 line = 0, col = 0;  // from 1
};

// A connection of an instance's port: `.a(x)` (port a, expression x), `.a`
// (port and expression both a), or by position (port "").
struct HdlConn {
    std::string port, expr;
    HdlPlace at, end;  // where it starts, and the place just after it
};

struct HdlInstance {
    std::string name, module;  // u_rx, uart_rx
    std::string scope;         // the generate blocks it is in ("g_loop"), dotted
    HdlPlace at;
    HdlPlace start;            // where it starts: its module's name
    // Its parameters' values given (`#(.W(16))`; by position, name ""), as written.
    std::vector<std::pair<std::string, std::string>> params;
    std::vector<HdlConn> conns;  // its ports' connections, in the order written
    bool wildcard = false;       // .* among them
    HdlPlace close;              // the ) that ends its port list
};

// A module's parameter (or localparam): its value as written (a default,
// "" for none), in the order declared.
struct HdlParam {
    std::string name, value;
    bool local = false;  // localparam (not one an instance can set)
    HdlPlace at;
    bool type = false;   // `parameter type T`: its value is a type
};

// An enumeration's names by their values, as SystemVerilog numbers them.
using HdlEnum = std::vector<std::pair<u64, std::string>>;

// A module's port: its direction, and its packed range where it has one with numbers ([7:0]).
struct HdlPort {
    std::string name, dir;  // dir: input, output, inout
    bool ranged = false;
    i32 msb = 0, lsb = 0;
    std::string range, type;  // its packed range as written ("[W-1:0]"), and its type by name (state_t), where it has them
    std::string written, array;  // (Verilog's) all that is between its direction and its name ("logic signed [3:0][7:0]", "pkg::state_t"), and an array's ranges after the name ("[0:3]")
};

struct HdlModule {
    std::string name;
    std::vector<HdlPort> ports;  // in the order declared
    HdlPlace at;
    std::map<std::string, HdlPlace> signals;  // ports, nets, variables, parameters
    std::map<std::string, HdlPlace> types;    // its typedefs' names (state_t)
    std::map<std::string, std::string> values;  // an enum typedef's names, each to its type's (IDLE: state_t)
    std::vector<std::string> labels;          // its generate (and begin) blocks' labels
    std::vector<HdlInstance> instances;
    std::vector<HdlParam> params;             // in the order declared, the header's first
    std::map<std::string, std::string> signal_types;  // a signal declared with a type by name: its type's (state: state_t)
    std::map<std::string, HdlEnum> enums;     // its enum typedefs' names and values, by type
    // A state machine's states that are localparams, not an enum: for each
    // signal a `case (signal)` is on, the localparams its items are named by.
    std::map<std::string, HdlEnum> case_names;
    // What its processes use as a clock, and as an asynchronous reset (true: when high; rtlcheck.hpp).
    std::set<std::string> clocks;
    std::map<std::string, bool> resets;
    bool is_interface = false;  // an interface, not a module
    bool vhdl = false;  // a VHDL entity (with its architectures): its names all in lower case
};

struct HdlIndex {
    std::map<std::string, HdlModule> modules;
    std::vector<std::string> tops;  // the modules no other instantiates, by name
    std::map<std::string, HdlEnum> enums;  // the enum typedefs of the packages (and every module's), by type
};

// The index of these sources (each a path and its text).
HdlIndex hdl_index(const std::vector<std::pair<std::string, std::string>>& files);
// The same a file at a time: what one source declares (its modules, its
// packages' and modules' enum typedefs, in the order written, and the
// modules it instantiates), kept while the file is unchanged; and the
// index of a design's files from theirs, in its list's order (where two
// declare a module, the first's).
struct HdlFileIndex {
    std::vector<HdlModule> modules;
    std::vector<std::pair<std::string, HdlEnum>> enums;
    std::set<std::string> instantiated;
    // A VHDL source: its path and text, read into the index with the others
    // by hdl_index_merge (an entity's architectures may be in other files).
    std::string vhdl_path, vhdl;
};
HdlFileIndex hdl_index_file(const std::string& path, std::string_view text);
HdlIndex hdl_index_merge(const std::vector<const HdlFileIndex*>& files);
// The module most of these ports are of (a constraint file's, "led" for
// led[3]): of several, one no other instantiates, then the one with the
// fewest ports besides. Null: no module has any.
const HdlModule* hdl_module_with_ports(const HdlIndex& ix, const std::set<std::string>& ports);
// The top of the design that goes on the chip, `said` the project's own (a
// file list's or the simulation's; "" none): that, but of a testbench (it has
// no ports) the module it tries, of several the one with the most ports.
// With none said, the first no other instantiates. "" with no modules.
std::string hdl_design_top(const HdlIndex& ix, const std::string& said);

// The hierarchy from each top, a line each: its depth (0 a top), the
// instance's name (a top's own name), its module, where it is.
struct HdlRow {
    u32 depth = 0;
    std::string name, module;
    HdlPlace at;
};
std::vector<HdlRow> hdl_tree(const HdlIndex& ix, u32 deepest = 32);

// Where a hierarchical name is declared: the instance it names, or the
// signal (*what says which, and the module it is in: "signal state in
// uart_rx"). False if no part of it is in the index. `sig`, for a signal:
// the module and the signal by themselves (empty: it is none).
struct HdlPathSignal {
    std::string module, name;
    bool made = false;  // (the path's own name is one a tool made from this one: state_q_0)
};
bool hdl_path_place(const HdlIndex& ix, std::string_view path, HdlPlace* at, std::string* what, HdlPathSignal* sig = nullptr);

// The module a hierarchical name's last part is declared in, and that
// part as the source names it (top.u_rx.state_reg[1]: uart_rx, "state").
// Null if the path leads to no module.
// (`down`: each instance passed on the way there, with the module it is in)
const HdlModule* hdl_path_signal(const HdlIndex& ix, std::string_view path, std::string* signal, std::vector<std::pair<const HdlModule*, const HdlInstance*>>* down = nullptr);

// A signal's names for its values: its enum type's (its module's typedef,
// else a package's), else the localparams a `case` on it is written with.
// False if it has none.
bool hdl_signal_names(const HdlIndex& ix, const HdlModule& m, const std::string& signal, HdlEnum* out);

// An instance's parameters, each its value: the instance's where it sets
// one (`given` true), else the module's default; `outer` the values of the
// module it is in (a value written as one of those names is that value),
// each worked out where it can be (W * 2 with W known).
struct HdlParamValue {
    std::string name, value;
    bool given = false;
};
std::vector<HdlParamValue> hdl_param_values(const HdlModule& m, const HdlInstance* in, const std::map<std::string, std::string>& outer);

// blit's own checks of a Verilog source's always blocks: a latch made
// where a combinational block (always @*, always_comb) leaves a variable
// unassigned on some path (an if with no else, a case with no default,
// and no value given before them), a blocking assignment (=) in a clocked
// block (always_ff, always @(posedge ...)), a non-blocking one (<=) in a
// combinational block. A case with no default is no latch where it is
// unique or priority, or its items name every value of what it is on (a
// signal whose width the text gives, all 2^w of them; one of an enum's
// type, the text's or a package's in `ix`, all its names); where blit
// cannot tell (casez's wildcards, a width that is a parameter), it says
// nothing, and the lint has the last word.
struct HdlCheck {
    u32 line = 0, col = 0;  // from 1
    std::string message;
};
std::vector<HdlCheck> hdl_checks(std::string_view text, const HdlIndex* ix = nullptr);

// Each connection of an instance whose module is in the index, by its
// port's name there: those given by position, those .* stands for (each to
// the signal of its name) and VHDL's in another case too.
std::vector<std::pair<std::string, HdlConn>> hdl_connections(const HdlIndex& ix, const HdlInstance& in);

// An instance's text for a module: its parameters with their defaults,
// its ports each by name and lined up, `ind` before each line.
std::string hdl_instance_text(const HdlModule& m, const std::string& name, const std::string& ind);

// Where the declaration of the name at `name` (an offset into a Verilog
// source) starts, which an attribute goes before: its statement, or its port
// in a module's header, on whatever line that is; and whether it declares
// other names too (`reg a, b;`).
struct HdlDeclaration {
    size_t at = 0;
    bool shared = false;
};
HdlDeclaration hdl_declaration_at(std::string_view src, size_t name);

// VHDL (vhdlindex.cpp), in the same index: an entity is a module (its
// generics its parameters), its architectures' signals, constants,
// enumeration types, generate labels and instances (`u : entity work.e
// port map (...)`, a component's) are its own. hdl_index reads a .vhd or
// .vhdl source this way.
bool vhdl_source_name(std::string_view path);
bool hdl_source_name(std::string_view path);  // (VHDL's, or Verilog's or SystemVerilog's)
void vhdl_index_into(const std::string& path, std::string_view text, HdlIndex* ix, std::set<std::string>* instantiated);
void vhdl_link(HdlIndex* ix, std::set<std::string>* instantiated);  // (after every source: the modules the instances name)
// Of these VHDL sources (each a path and its text), those `file` needs
// analysed before it, one after another as GHDL and nvc want them: the ones
// with the packages, contexts and entities it names of `work`, what those
// need first. Not the others (a testbench of `file` is not of them).
std::vector<std::string> vhdl_needs(const std::vector<std::pair<std::string, std::string>>& files, const std::string& file);
// An instance of an entity (`u : entity work.e generic map (...) port map
// (...);`), `ind` before each line; and a testbench for it: its clock
// toggling (`clock`, "" for none), its reset (`reset`, active low if
// `reset_low`) held at the start, its inputs at '0'.
std::string vhdl_instance_text(const HdlModule& m, const std::string& name, const std::string& ind);
std::string vhdl_testbench_text(const HdlModule& m, const std::string& tb, const std::string& clock, const std::string& reset, bool reset_low);
// A VHDL source's testbenches: its entities with no ports, each its line (from 0) and name.
std::vector<std::pair<u32, std::string>> vhdl_testbenches(const std::string& path, std::string_view text);

}  // namespace blit

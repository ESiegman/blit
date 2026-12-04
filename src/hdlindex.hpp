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
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HdlPlace {
    std::string file;
    u32 line = 0, col = 0;  // from 1
};

struct HdlInstance {
    std::string name, module;  // u_rx, uart_rx
    std::string scope;         // the generate blocks it is in ("g_loop"), dotted
    HdlPlace at;
};

// A module's port: its direction, and its packed range where it has one with numbers ([7:0]).
struct HdlPort {
    std::string name, dir;  // dir: input, output, inout
    bool ranged = false;
    i32 msb = 0, lsb = 0;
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
};

struct HdlIndex {
    std::map<std::string, HdlModule> modules;
    std::vector<std::string> tops;  // the modules no other instantiates, by name
};

// The index of these sources (each a path and its text).
HdlIndex hdl_index(const std::vector<std::pair<std::string, std::string>>& files);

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
// uart_rx"). False if no part of it is in the index.
bool hdl_path_place(const HdlIndex& ix, std::string_view path, HdlPlace* at, std::string* what);

}  // namespace blit

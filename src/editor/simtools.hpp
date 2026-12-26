#pragma once
// The simulators blit knows, by the names they and their programs go by:
// what a setting's name means (svconfig.hpp) and what a command line runs
// (simrun.hpp) are both read from this one table. Knows no window.
#include <string_view>

namespace blit {

struct SimProgram {
    std::string_view name;   // in lower case
    std::string_view tool;   // "questa": the one name blit's files keep for it
    std::string_view shown;  // "Questa"
    // Its program, run in a command, makes the command a simulation. (Not a
    // compiler that has a program of its own for the run after it; nor
    // Verilator, GHDL and nvc, which simulate or not by their options.)
    bool simulates = false;
};

inline constexpr SimProgram kSimPrograms[] = {
    {"verilator", "verilator", "Verilator"},
    {"icarus", "icarus", "Icarus"},
    {"iverilog", "icarus", "Icarus", true},
    {"vvp", "icarus", "Icarus", true},
    {"questa", "questa", "Questa"},
    {"questasim", "questa", "Questa"},
    {"modelsim", "questa", "Questa"},
    {"vsim", "questa", "Questa", true},
    {"vlog", "questa", "Questa"},
    {"xcelium", "xcelium", "Xcelium"},
    {"xrun", "xcelium", "Xcelium", true},
    {"ius", "xcelium", "Xcelium"},
    {"incisive", "xcelium", "Xcelium"},
    {"vcs", "vcs", "VCS", true},
    {"simv", "vcs", "VCS", true},  // (the program vcs makes)
    {"xsim", "xsim", "xsim", true},
    {"xelab", "xsim", "xsim", true},
    {"xvlog", "xsim", "xsim", true},
    {"vivado", "xsim", "xsim"},
    {"ghdl", "ghdl", "GHDL"},
    {"nvc", "nvc", "nvc"},
};

}  // namespace blit

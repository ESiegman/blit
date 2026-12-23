#pragma once
// A Zynq-7000's processor system set up by gdb: Vivado's ps7_init.tcl (in
// the .xsa: the clocks, the DDR and the pins, as the design has them, a
// list of masked writes and waits for each version of the silicon) as a
// file of gdb commands. The tool that runs that Tcl (AMD's xsdb) sets it up
// itself; a debugger through OpenOCD has only gdb to. Pure: text in, text out.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// False, and why, when it is not one, or does something this does not read.
bool psinit_gdb(std::string_view tcl, std::string* out, std::string* why);

}  // namespace blit

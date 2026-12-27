#pragma once
// The shell command lines blit runs Vivado's simulator by, where more than
// one place writes them: a testbench on its own, an imported project's, a
// configuration's.
#include <string>
#include "shell.hpp"

namespace blit {

// The command that writes xsim's Tcl script `tcl` for a run with waves:
// every signal under `top` logged into the VCD `vcd` (all levels), the
// simulation run to its end, the VCD closed, xsim quit (as -R would).
// xsim -tclbatch TCL then runs it.
inline std::string xsim_waves_script(const std::string& vcd, const std::string& tcl, const std::string& top) {
    // (The top's alone: a package is a scope beside it, UVM's with hundreds of its own. All, where the top goes by another name.)
    return "printf 'open_vcd %s\\nif {[catch {log_vcd /%s/*}]} {log_vcd /*}\\nrun -all\\nclose_vcd\\nquit\\n' " + sh_word(vcd) + " " + sh_word(top.substr(top.rfind('.') + 1)) + " > " + sh_word(tcl);
}

// The command that has $amd say what xelab needs for AMD's primitives and
// macros (BUFG, xpm_...), as Vivado's own runs give it: their libraries, and
// beside the top Vivado's glbl, whose reset they wait for. Empty without its
// glbl.v (no Vivado's folder).
inline std::string xsim_amd() {
    return "glbl=$(dirname \"$(command -v xvlog)\")/../data/verilog/src/glbl.v && amd= && if [ -f \"$glbl\" ]; then xvlog --nolog \"$glbl\" && amd='glbl -L unisims_ver -L unimacro_ver -L secureip -L xpm'; fi";
}

// The command that makes the snapshot TOP_sim of what xvlog and xvhdl have read.
inline std::string xsim_elaborate(const std::string& top) {
    return xsim_amd() + " && xelab --nolog -debug typical " + sh_word(top) + " $amd -s " + sh_word(top + "_sim");
}

}  // namespace blit

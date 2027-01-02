// The HDL's and the FPGA's commands: the schematic, simulation and
// regressions, UVM, Vivado's runs, HLS, the ILA and the Tcl console.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "flash.hpp"
#include "appaxicompose.hpp"
#include "appbram.hpp"
#include "appclocks.hpp"
#include "appflash.hpp"
#include "appfpgagen.hpp"
#include "appfpgamsg.hpp"
#include "appasicflow.hpp"
#include "appfloorplan.hpp"
#include "appnetlist.hpp"
#include "appfpgaresults.hpp"
#include "appfpgause.hpp"
#include "apppoweract.hpp"
#include "apprulecheck.hpp"
#include "appfuzz.hpp"
#include "apptestbench.hpp"
#include "apphdl.hpp"
#include "apphdlpkg.hpp"
#include "apphls.hpp"
#include "appbusregs.hpp"
#include "apptrig.hpp"
#include "appcustominsn.hpp"
#include "apprvplay.hpp"
#include "appdesigngraph.hpp"
#include "appcheckpoint.hpp"
#include "appcosim.hpp"
#include "appsimdebug.hpp"
#include "appila.hpp"
#include "apppins.hpp"
#include "appreport.hpp"
#include "appsim.hpp"
#include "appsv.hpp"
#include "apptcl.hpp"

namespace blit {

BLIT_COMMANDS(Hdl, 2400) {
    cmds.own("Show the schematic", {}, [this] { hdl().schematic_open(); }).needs |= kNeedFpga;
    cmds.own("Show the state machines", {}, [this] { hdl().schematic_open(true); }).needs |= kNeedFpga;
    cmds.own("Show the name at the cursor in the schematic", {}, [this] { hdl().schematic_here(); }).needs |= kNeedFpga;
    cmds.own("Show the design hierarchy", {}, [this] { hdl().hdl_hierarchy(); }).needs |= kNeedFpga;
    cmds.own("Show the Verilog made from this line, or its source", {}, [this] { hdl().hdl_made_here(); }).needs |= kNeedHdl;
    cmds.own("Show the block diagram (instances and the bundles between them)", {}, [this] { hdl().hdl_blocks_show(); }).needs |= kNeedFpga;
    cmds.own("Show the clock domains and their crossings", {}, [this] { hdl().hdl_cdc_show(); }).needs |= kNeedFpga;
    cmds.own("Waive the clock-domain problem\xE2\x80\xA6", {}, [this] { hdl().hdl_cdc_waive(); }).needs |= kNeedHdl;
    cmds.own("Show the block design\xE2\x80\xA6", {}, [this] { hdl().bd_show(); }).needs |= kNeedFpga;
    cmds.own("Add the signal at the cursor to the waves", {}, [this] { hdl().hdl_wave_add_here(); }).needs |= kNeedHdl;
    cmds.own("Show the drivers and loads of the signal at the cursor", {}, [this] { hdl().hdl_drivers_here(); }).needs |= kNeedHdl;
    // SystemVerilog verification (appsv.cpp).
    cmds.own("Choose the simulation configuration\xE2\x80\xA6", {}, [this] { sv().config_pick(); }).needs |= kNeedHdl;
    cmds.own("Edit the simulation configurations", {}, [this] { sv().config_edit(); }).needs |= kNeedHdl;
    cmds.own("New simulation configuration\xE2\x80\xA6", {}, [this] { sv().config_new(); }).needs |= kNeedHdl;
    cmds.own_main("Run the simulation\xE2\x80\xA6", {}, [this] { sv().run_ask(); }, kNeedHdl);
    cmds.own("Debug the simulation line by line\xE2\x80\xA6", {}, [this] { sim_debug().ask(); }).needs |= kNeedHdl;
    cmds.own("Step to the next clock edge", {}, [this] { sim_debug().step_clock(); }).needs |= kNeedHdl;
    cmds.own("Profile the simulation (Verilator)", {}, [this] { sv().profile(); }).needs |= kNeedHdl;
    cmds.own("Show the HDL cores (FuseSoC, Bender)", {}, [this] { hdl_pkg().cores_show(); });
    cmds.own("Make a simulation configuration from a core\xE2\x80\xA6", {}, [this] { hdl_pkg().core_sim(); }).needs |= kNeedHdl;
    cmds.own("Fetch the HDL dependencies (bender, fusesoc)", {}, [this] { hdl_pkg().deps_fetch(); });
    cmds.own("Run a regression\xE2\x80\xA6", {}, [this] { sv().regress_pick(); }).needs |= kNeedHdl;
    cmds.own("Stop the regression", {}, [this] { sv().regress_stop(); }).needs |= kNeedHdl;
    cmds.own("Show a kept regression run\xE2\x80\xA6", {}, [this] { sv().regress_runs(); }).needs |= kNeedHdl;
    cmds.own("Open a simulation log\xE2\x80\xA6", {}, [this] { sv().log_pick(); }).needs |= kNeedHdl;
    cmds.own("Show the assertions", {}, [this] { sv().asserts_here(); }).needs |= kNeedHdl;
    cmds.own("Show the assertions across seeds", {}, [this] { sv().matrix_show(); }).needs |= kNeedHdl;
    cmds.own("Open a folder of assertion results\xE2\x80\xA6", {}, [this] { sv().matrix_folder(); }).needs |= kNeedHdl;
    cmds.own("Load functional coverage\xE2\x80\xA6", {}, [this] { sv().cov_pick(); }).needs |= kNeedHdl;
    cmds.own("Show the UVM class hierarchy", {}, [this] { sv().uvm_classes(); }).needs |= kNeedHdl;
    cmds.own("Show the UVM factory overrides", {}, [this] { sv().uvm_factory(); }).needs |= kNeedHdl;
    cmds.own("Trace uvm_config_db's sets and gets", {}, [this] { sv().uvm_config_db(); }).needs |= kNeedHdl;
    cmds.own("Show the UVM TLM connections", {}, [this] { sv().uvm_tlm(); }).needs |= kNeedHdl;
    cmds.own("Show the constraints of the class at the cursor", {}, [this] { sv().rand_here(); }).needs |= kNeedHdl;
    cmds.own("Open a register map\xE2\x80\xA6", {}, [this] { sv().regs_pick(); }).needs |= kNeedHdl;
    cmds.own("Go to the hardware register", {}, [this] { bus_regs().hardware(); });
    cmds.own("Go to the firmware that uses the register", {}, [this] { bus_regs().firmware(); });
    cmds.own("Read and write registers over the bus", {}, [this] { bus_regs().show(); });
    cmds.own("Check the registers against the RTL and the firmware", {}, [this] { bus_regs().agree(); });
    cmds.own("Edit the register maps and the bus bridge", {}, [this] { bus_regs().edit_maps(); });
    cmds.own("Generate the system's HDL from its blocks", {}, [this] { axi_compose().generate(); });
    cmds.own("Co-simulate the firmware and the design", {}, [this] { cosim().run(); });
    cmds.own("Debug the firmware against the simulated design", {}, [this] { cosim().debug(); });
    cmds.own("Set up a co-simulation for a module\xE2\x80\xA6", {}, [this] { cosim().set_up(); });
    cmds.own("Choose the co-simulation\xE2\x80\xA6", {}, [this] { cosim().choose(); });
    cmds.own("Edit the co-simulations", {}, [this] { cosim().edit(); });
    cmds.own("Stop the firmware when the design does\xE2\x80\xA6", {}, [this] { cosim().stop_when(); });
    cmds.own("Write the register map as a UVM package", {}, [this] { sv().regs_write(false); }).needs |= kNeedHdl;
    cmds.own("Write the register map as a C header", {}, [this] { sv().regs_write(true); }).needs |= kNeedHdl;
    cmds.own("Trace the X at the waves' cursor back", {}, [this] { sv().xtrace(); }).needs |= kNeedHdl;
    cmds.own("Why does the signal have this value at the waves' cursor?", {}, [this] { sv().why_failed(); }).needs |= kNeedHdl;
    cmds.own("Show the valid/ready throughput of the handshakes in the waves", {}, [this] { sv().flow(); }).needs |= kNeedHdl;
    cmds.own("Show the pipeline diagram from the waves", {}, [this] { sv().pipeline(); }).needs |= kNeedHdl;
    cmds.own("Explain the failed assertion in the waves", {}, [this] { sv().explain(); }).needs |= kNeedHdl;
    cmds.own("Insert an instance of a module\xE2\x80\xA6", {}, [this] { hdl().hdl_insert_instance(); }).needs |= kNeedHdl;
    cmds.own("Connect the instance's ports to same-named signals", {}, [this] { hdl().hdl_connect_ports(false); }).needs |= kNeedHdl;
    cmds.own("Add the instance's missing ports", {}, [this] { hdl().hdl_connect_ports(true); }).needs |= kNeedHdl;
    cmds.own("Go to the port's declaration in the RTL", {}, [this] { pins().xdc_goto_port(true); }).needs |= kNeedHdl;
    cmds.own("Import a Vivado project (.xpr)\xE2\x80\xA6", {}, [this] { fpga_gen().fpga_import_xpr(); }).needs |= kNeedFpga;
    cmds.own("Make a clock (PLL or MMCM)\xE2\x80\xA6", {}, [this] { clocks().pick(true); }).needs |= kNeedFpga;
    cmds.renamed("Make a clock (MMCM)\xE2\x80\xA6", "Make a clock (PLL or MMCM)\xE2\x80\xA6");
    cmds.own("Regenerate the IP (.xci)", {}, [this] { fpga_gen().fpga_ip_regenerate(); }).needs |= kNeedFpga;
    cmds.own("Mark the signal for debug", {}, [this] { fpga_gen().hdl_mark_debug(); }).needs |= kNeedFpga;
    cmds.own("Set up an ILA for the signals marked for debug\xE2\x80\xA6", {}, [this] { fpga_gen().hdl_ila_setup(); }).needs |= kNeedFpga;
    cmds.own("Run this testbench", {}, [this] { fpga_gen().hdl_run_testbench(); }).needs |= kNeedHdl;
    cmds.own("Fuzz the design with coverage (Verilator)\xE2\x80\xA6", {}, [this] { fuzz().hdl_fuzz(); });
    cmds.own("Run the simulation with checkpoints\xE2\x80\xA6", {}, [this] { checkpoints().run(); }).needs |= kNeedHdl;
    cmds.own("Restart the simulation from the checkpoint before the cursor", {}, [this] { checkpoints().restart(); }).needs |= kNeedHdl;
    cmds.own("Restart the simulation from a checkpoint\xE2\x80\xA6", {}, [this] { checkpoints().choose(); }).needs |= kNeedHdl;
    cmds.own("Check the restarted simulation against a full run", {}, [this] { checkpoints().check(); }).needs |= kNeedHdl;
    cmds.own("Show the simulation's checkpoints", {}, [this] { checkpoints().show(); }).needs |= kNeedHdl;
    cmds.own("Rerun the simulation on each save (on or off)", {}, [this] { sim_runs().on_save_toggle(); }).needs |= kNeedHdl;
    cmds.own("Write a testbench for a module\xE2\x80\xA6", {}, [this] { fpga_gen().hdl_testbench(); }).needs |= kNeedHdl;
    cmds.own("Write a cocotb testbench for a module\xE2\x80\xA6", {}, [this] { testbenches().cocotb(); }).needs |= kNeedHdl;
    cmds.own("Write a UVM testbench for a module\xE2\x80\xA6", {}, [this] { testbenches().uvm(); }).needs |= kNeedHdl;
    cmds.own("Write a testbench that replays the waves\xE2\x80\xA6", {}, [this] { testbenches().replay(); }).needs |= kNeedHdl;
    cmds.own("Show the report's tables", {}, [this] { fpga_reports().tables(); }).needs |= kNeedHdl;
    cmds.own("Show the run's results", {}, [this] { fpga_runs().show_results(); }).needs |= kNeedChip;
    cmds.own("Show the timing paths", {}, [this] { fpga_runs().timing_show(); }).needs |= kNeedChip;
    cmds.own("Show the floorplan", {}, [this] { floorplan().show(false); }).needs |= kNeedChip;
    cmds.own("Show the routing congestion", {}, [this] { floorplan().show(true); }).needs |= kNeedChip;
    cmds.own("Show the ASIC flow", {}, [this] { asic_flow().show(); }).needs |= kNeedChip;
    cmds.own("Go to why the ASIC flow failed", {}, [this] { asic_flow().show_cause(); }).needs |= kNeedChip;
    cmds.own("Read the floorplan from Vivado", {}, [this] { floorplan().from_vivado(); }).needs |= kNeedFpga;
    cmds.own("Show the vendor's schematic", {}, [this] { netlist().show(); }).needs |= kNeedFpga;
    cmds.own("Read the schematic from Vivado", {}, [this] { netlist().from_vivado(); }).needs |= kNeedFpga;
    cmds.own("Draw the worst timing path from the vendor's netlist", {}, [this] { netlist().show_path(0); }).needs |= kNeedFpga;
    cmds.own("Show the pins", {}, [this] { pins().show(); }).needs |= kNeedFpga;
    cmds.own("Show the ILA", {}, [this] { ila().show(); }).needs |= kNeedFpga;
    cmds.own("Trigger on one event after another\xE2\x80\xA6", {}, [this] { triggers().show(); }).needs |= kNeedHdl;
    cmds.own("Show the custom instructions", {}, [this] { custom_insns().show(); });
    cmds.own("Step through RISC-V assembly on a model core", {}, [this] { rv_play().open(); });
    cmds.own("Show the interrupt latency", {}, [this] { custom_insns().latency(); });
    cmds.own("Show what the build reads", {}, [this] { design_graphs().sources(); }).needs |= kNeedHdl;
    cmds.own("Show what the constraints cover", {}, [this] { design_graphs().constraints(); }).needs |= kNeedFpga;
    cmds.own("Constrain a clock\xE2\x80\xA6", {}, [this] { design_graphs().constrain_clock(); }).needs |= kNeedFpga;
    cmds.own("Show the VIO probes", {}, [this] { ila().show(true); }).needs |= kNeedFpga;
    cmds.own_main("Run the HLS C simulation", {}, [this] { hls().step(0); }, kNeedHls);
    cmds.own("Run HLS synthesis", {}, [this] { hls().step(1); }).needs |= kNeedHls;
    cmds.own("Run the HLS C/RTL co-simulation", {}, [this] { hls().step(2); }).needs |= kNeedHls;
    cmds.own("Show the HLS report", {}, [this] { hls().show(); }).needs |= kNeedHlsRun;
    cmds.own("Show the HLS schedule", {}, [this] { hls().schedule(); }).needs |= kNeedHlsRun;
    cmds.own("Read the part's pins from Vivado", {}, [this] { pins().from_vivado(); }).needs |= kNeedFpga;
    cmds.own("Show the placed design", {}, [this] { fpga_runs().picture(false); }).needs |= kNeedFpga;
    cmds.own("Show the routed design", {}, [this] { fpga_runs().picture(true); }).needs |= kNeedFpga;
    cmds.own("Point clangd at Vitis HLS's headers", {}, [this] { hls().clangd(); }).needs |= kNeedHls;
    cmds.own("Show the accepted findings", {}, [this] { rule_checks().accepted_page(); });
    cmds.own("Move the older waiver files into one", {}, [this] { rule_checks().accepted_move_older(); });
    cmds.own("Waive the Verilator warning\xE2\x80\xA6", {}, [this] { fpga_msgs().lint_waive(); });
    cmds.own("Open the Tcl console\xE2\x80\xA6", {}, [this] { tcl().open(); }).needs |= kNeedFpga;
    cmds.own("Open the routed checkpoint in the Tcl console", {}, [this] { tcl().open_checkpoint(); }).needs |= kNeedFpga;
    cmds.own("Send the lines to the Tcl console", {}, [this] { tcl().send_lines(); }).needs |= kNeedFpga;
    cmds.own("Interrupt the Tcl command", {}, [this] { tcl().interrupt(); }).needs |= kNeedFpga;
    cmds.own("End the Tcl session", {}, [this] { tcl().end(); }).needs |= kNeedFpga;
    cmds.own("Explain the Vivado message", {}, [this] { fpga_msgs().explain(false); }).needs |= kNeedFpga;
    cmds.own("Show Vivado's messages explained", {}, [this] { fpga_msgs().explain(true); }).needs |= kNeedFpga;
    cmds.own("Hide the picked Vivado message in the project", {}, [this] { fpga_msgs().hide_picked(); }).needs |= kNeedFpga;
    cmds.own("Write the hidden messages for Vivado (set_msg_config)", {}, [this] { fpga_msgs().rules_tcl(); }).needs |= kNeedFpga;
    cmds.own_main("Program the FPGA (SRAM)", {}, [this] { flashing().board(FlashMode::kSram, false); }, kNeedFpga | kNeedReady);
    cmds.own("Program the FPGA's flash", {}, [this] { flashing().board(FlashMode::kFpgaFlash, false); }).needs |= kNeedFpga | kNeedReady;
    // What an FPGA design's modules use, and since which commit (appfpgause.cpp).
    cmds.own("Show utilization by module", {}, [this] { fpga_use().modules(); }).needs |= kNeedFpga;
    cmds.own("Compare utilization by module with\xE2\x80\xA6", {}, [this] { fpga_use().compare_pick(); }).needs |= kNeedFpga;
    cmds.own("Show utilization and timing by commit", {}, [this] { fpga_use().trend(); }).needs |= kNeedFpga;
    // A design's power with a simulation's activity (apppoweract.cpp).
    cmds.own("Estimate power from activity", {}, [this] { power_activity().estimate(); }).needs |= kNeedFpga | kNeedHdl;
    // An FPGA's block RAM (appbram.cpp).
    cmds.own("Put the program in the bitstream's block RAM and load it", {}, [this] { bram().replace(BramFeature::Then::kLoad); }).needs |= kNeedFpga;
    cmds.own("Put the program in the bitstream's block RAM and write the FPGA's flash", {}, [this] { bram().replace(BramFeature::Then::kFlash); }).needs |= kNeedFpga;
    cmds.own("Put the program in the bitstream's block RAM", {}, [this] { bram().replace(BramFeature::Then::kNothing); }).needs |= kNeedFpga;
    cmds.own("Show the memory file as rows (.mem, .coe, $readmemh)", {}, [this] { bram().rows(); });
    cmds.own("Write a memory file to place a design with\xE2\x80\xA6", {}, [this] { bram().placeholder(); });
    cmds.own("Open the last run's waves", {}, [this] { sim_runs().last_waves(); }).needs |= kNeedHdl;  // (gW in Normal mode, kVimCommands)
}

}  // namespace blit

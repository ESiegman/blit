// MATLAB's and Simulink's commands.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "appfilter.hpp"
#include "appmatlab.hpp"
#include "appmatlabcheckup.hpp"
#include "appmatlabjobs.hpp"
#include "appmatlabcode.hpp"
#include "appmex.hpp"
#include "appmltbx.hpp"
#include "appnotebook.hpp"
#include "appprojbox.hpp"
#include "appslx.hpp"

namespace blit {

BLIT_COMMANDS(Matlab, 2300) {
    // An FPGA tool's Tcl shell, kept running (apptcl.cpp).
    // MATLAB: the MATLAB blit keeps running, at its prompt (appmatlabui.cpp).
    cmds.own("Check the MATLAB file (checkcode)", {}, [this] { matlab_code().check(); }).needs |= kNeedMatlab;
    cmds.own("Make every fix MATLAB's checker has for the file", {}, [this] { matlab_code().fix_all(); }).needs |= kNeedMatlab;
    cmds.own("Open the MATLAB command window", {}, [this] { matlab().console(); }).needs |= kNeedMatlab;
    cmds.own("Debug the MEX file in MATLAB", {}, [this] { mex().debug(); }).needs |= kNeedMatlab;
    cmds.own("Run the lines in MATLAB", {}, [this] { matlab().send_lines(); }).needs |= kNeedMatlab;
    cmds.own("Run the MATLAB section", {}, [this] { if (!notebooks().run_cell()) notify("The file has no %% sections"); }).needs |= kNeedMatlab;
    cmds.own("Run all the MATLAB sections", {}, [this] { notebooks().run_all(); }).needs |= kNeedMatlab;
    cmds.own("Show live values beside the MATLAB code", {}, [this] { proj_boxes().toggle(); }).needs |= kNeedMatlab;
    cmds.own("Interrupt MATLAB", {}, [this] { matlab().interrupt(); }).needs |= kNeedMatlab;
    cmds.own("Restart MATLAB", {}, [this] { matlab().restart(); }).needs |= kNeedMatlab;
    cmds.own("Show MATLAB's workspace", {}, [this] { matlab().workspace(); }).needs |= kNeedMatlab;
    cmds.own("Show MATLAB's path", {}, [this] { matlab().path(); }).needs |= kNeedMatlab;
    cmds.own("Add a folder to MATLAB's path\xE2\x80\xA6", {}, [this] { matlab().path_add(); }).needs |= kNeedMatlab;
    cmds.own("Save MATLAB's path in the project's startup.m", {}, [this] { matlab().path_save(); }).needs |= kNeedMatlab;
    cmds.own("Find the project's functions that shadow MATLAB's", {}, [this] { matlab().shadows(); }).needs |= kNeedMatlab;
    cmds.own("MATLAB: stop on errors (on or off)", {}, [this] { matlab().stop_on(0); }).needs |= kNeedMatlab;
    cmds.own("MATLAB: stop on warnings (on or off)", {}, [this] { matlab().stop_on(1); }).needs |= kNeedMatlab;
    cmds.own("MATLAB: stop on NaN or Inf (on or off)", {}, [this] { matlab().stop_on(2); }).needs |= kNeedMatlab;
    cmds.own("Choose the project's MATLAB\xE2\x80\xA6", {}, [this] { matlab().release_pick(); }).needs |= kNeedMatlab;
    cmds.own("Export the figure\xE2\x80\xA6", {}, [this] { matlab().export_figure(); }).needs |= kNeedMatlab;
    cmds.own("Publish the MATLAB script as HTML", {}, [this] { matlab().publish("html"); }).needs |= kNeedMatlab;
    cmds.own("Publish the MATLAB script as PDF", {}, [this] { matlab().publish("pdf"); }).needs |= kNeedMatlab;
    cmds.own("Import the live script as a .m", {}, [this] { matlab().import_mlx(); }).needs |= kNeedMatlab;
    cmds.own("Save the live script as plain text (.m)\xE2\x80\xA6", {}, [this] { matlab().mlx_live(); }).needs |= kNeedMatlab;
    cmds.own("Save the script as a live script (.mlx)\xE2\x80\xA6", {}, [this] { matlab().mlx_make(); }).needs |= kNeedMatlab;
    cmds.own("Run the MATLAB file in Octave too (what it lacks)", {}, [this] { matlab_checkup().both(); }).needs |= kNeedMatlab;
    cmds.own("Show what slows MATLAB's startup", {}, [this] { matlab_checkup().startup(); }).needs |= kNeedMatlab;
    cmds.own("Show the toolboxes and licences the project needs", {}, [this] { matlab_checkup().needs(); }).needs |= kNeedMatlab;
    cmds.own("Package the MATLAB toolbox (.mltbx)", {}, [this] { matlab_tools().toolbox_package(); }).needs |= kNeedMatlab;
    cmds.own("Show what the MATLAB function needs (files and toolboxes)", {}, [this] { matlab_tools().depends(); }).needs |= kNeedMatlab;
    cmds.own("Generate C from the MATLAB function (MATLAB Coder)\xE2\x80\xA6", {}, [this] { matlab_tools().codegen(); }).needs |= kNeedMatlab;
    cmds.own("Install a MATLAB toolbox\xE2\x80\xA6", {}, [this] { matlab_tools().toolbox_install(); }).needs |= kNeedMatlab;
    cmds.own("Show MATLAB's parallel pool and batch jobs", {}, [this] { matlab_jobs().open(); }).needs |= kNeedMatlab;
    cmds.own("Start or stop MATLAB's parallel pool\xE2\x80\xA6", {}, [this] { matlab_jobs().pool(); }).needs |= kNeedMatlab;
    cmds.own("Send the MATLAB file as a batch job\xE2\x80\xA6", {}, [this] { matlab_jobs().send(); }).needs |= kNeedMatlab;
    cmds.own("Show the Simulink model", {}, [this] { slx().show(); }).needs |= kNeedMatlab;
    cmds.own("Run the Simulink model (sim)", {}, [this] { slx().run(); }).needs |= kNeedMatlab;
    cmds.own("Compare fixed point with floating point\xE2\x80\xA6", {}, [this] { slx().compare(); }).needs |= kNeedMatlab;
    cmds.own("Go to the generated code, or back to its source", {}, [this] { slx().go(); });
    cmds.own("Plot a system's step, Bode and pole-zero\xE2\x80\xA6", {}, [this] { matlab().viewer(0); }).needs |= kNeedMatlab;
    cmds.own("Plot a filter's response or a signal's spectrum\xE2\x80\xA6", {}, [this] { matlab().viewer(1); }).needs |= kNeedMatlab;
    cmds.own("Quantize a filter from MATLAB\xE2\x80\xA6", {}, [this] { filters().from_matlab(); }).needs |= kNeedMatlab;
}

}  // namespace blit

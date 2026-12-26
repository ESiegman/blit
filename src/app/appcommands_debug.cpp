// The debugger's commands: starting, stepping (back too, with rr),
// breakpoints, the values at the cursor, a board's memory and live watch;
// the side panel's Debug tab.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "appmpi.hpp"
#include "appmpimap.hpp"
#include "appmpivalues.hpp"
#include "apppanel.hpp"
#include "debugger.hpp"
#include "appbundle.hpp"
#include "appdebug.hpp"
#include "appdebugdata.hpp"
#include "appprecision.hpp"
#include "appstepcheck.hpp"
#include "appnotebook.hpp"
#include "apppytools.hpp"
#include "appscriptdebug.hpp"

namespace blit {

BLIT_COMMANDS(Debug, 2000) {
    const size_t first = cmds.list.all.size();
    cmds.own("Save the debug state as a bundle to share\xE2\x80\xA6", {}, [this] { bundles().save(); });
    cmds.own("Open a debug bundle\xE2\x80\xA6", {}, [this] { bundles().choose(); });
    cmds.own("Show the value at the cursor", {}, [this] { debug().value_at_cursor(); });
    cmds.own("Plot the array at the cursor", {}, [this] { debug().value_plot(); });
    cmds.own("Show the array at the cursor as a picture", {}, [this] { debug().array_picture(); });
    cmds.own("Show the value at the cursor in its own view", {}, [this] { debug().value_view(false); });
    cmds.own("Show the value at the cursor as a graph of its links", {}, [this] { debug().value_view(true); });
    cmds.own("Show the threads by stack and their locks", {}, [this] { debug().threads_show(); });
    cmds.own("Record the order threads take locks (on or off)", {}, [this] { debug_data().locks_record(); });
    cmds.own("Show the order threads take locks", {}, [this] { debug_data().locks_show(); });
    cmds.own("Find the lines that lose precision", {}, [this] { precision().find(false); });
    cmds.own("Find the lines that lose precision with\xE2\x80\xA6", {}, [this] { precision().find(true); });
    cmds.own("Stop the precision check", {}, [this] { precision().stop(); });
    cmds.own("Show the lines that lose precision", {}, [this] { precision().show(); });
    cmds.own("Follow a bad result to its cause", {}, [this] { precision().follow(); });
    cmds.own("Find the first step whose result changes\xE2\x80\xA6", {}, [this] { step_check().find(); });
    cmds.own("Show the first step whose result changes", {}, [this] { step_check().show(); });
    cmds.own("Stop looking for the step that changes", {}, [this] { step_check().stop(); });
    cmds.own("Show the vector registers", {}, [this] { debug_data().vectors_show(); });
    cmds.own("Show what the log points say", {}, [this] { debug_data().logs_show(); });
    cmds.own("Plot the log points' numbers", {}, [this] { debug_data().logs_plot(); });
    cmds.own("Debug init.lua and the plugins", {}, [this] { script_debug().start(); });
    cmds.own("Show the scripts' events as they happen", {}, [this] { script_debug().events_show(); });
    cmds.own("Start or continue debugging", {key(SDLK_F5)}, [this] { debug().start(); });
    cmds.own("Stop debugging", {key(SDLK_F5, kS)}, [this] { dbg().debug_command("stop"); });
    cmds.own("Restart debugging", {key(SDLK_F5, kP | kS)}, [this] { dbg().debug_restart(); });
    cmds.own("Pause the program being debugged", {key(SDLK_F6)}, [this] { dbg().debug_command("pause"); });
    cmds.own("Add or remove a breakpoint", {key(SDLK_F9)}, [this] { dbg().debug_toggle_break(); });
    cmds.own("Set a breakpoint's condition and hit count\xE2\x80\xA6", {key(SDLK_F9, kS)}, [this] { dbg().debug_edit_break(); });
    cmds.own("Enable or disable the breakpoint", {}, [this] { dbg().debug_enable_break(); });
    cmds.own("Add a conditional breakpoint\xE2\x80\xA6", {}, [this] { dbg().debug_edit_break(1); });
    cmds.own("Add a logpoint\xE2\x80\xA6", {}, [this] { dbg().debug_edit_break(2); });
    cmds.own("Go to the next breakpoint", {}, [this] { debug().break_step(1); });
    cmds.own("Go to the previous breakpoint", {}, [this] { debug().break_step(-1); });
    cmds.own("Remove every breakpoint", {}, [this] { dbg().debug_breaks_every(true); });
    cmds.own("Disable every breakpoint (or enable them)", {}, [this] { dbg().debug_breaks_every(false); });
    cmds.own("Step over", {key(SDLK_F10)}, [this] { dbg().debug_command("next"); });
    // (F11 shows the desktop on a Mac as it comes: F7 too.)
    // (F10, F11, Shift+F11 as one scheme, Visual Studio's, shown first; F7 too,
    // shown first on a Mac, where F11 is Show Desktop unless that is turned off.)
    cmds.own("Step into", mac_keys() ? std::vector<Chord>{key(SDLK_F7), key(SDLK_F11)} : std::vector<Chord>{key(SDLK_F11), key(SDLK_F7)}, [this] { dbg().debug_command("stepIn"); });
    cmds.own("Step out", {key(SDLK_F11, kS)}, [this] { dbg().debug_command("stepOut"); });
    cmds.own("Evaluate an expression while stopped\xE2\x80\xA6", {key(SDLK_Y, kP | kS)}, [this] { dbg().debug_evaluate(); });
    cmds.own("Show the debug console", {key(SDLK_Y, kP | kA)}, [this] { debug().console(true); });
    cmds.tab("Show Debug", {key(SDLK_D, kP | kS)}, Commands::kDebug);
    cmds.own("Attach the debugger to a process\xE2\x80\xA6", {}, [this] { dbg().debug_attach_pick(); });
    cmds.own("Attach to debugpy listening\xE2\x80\xA6", {}, [this] { dbg().debug_py_listen_pick(); });
    cmds.own("Attach debugpy to a Python process\xE2\x80\xA6", {}, [this] { dbg().debug_py_attach_pick(); });
    cmds.own("Attach the native debugger to the Python program", {}, [this] { dbg().debug_native_too(); });
    cmds.own("Debug Python and native together", {}, [this] {
        // (A pytest file in front: the test at the cursor, under debugpy with
        // the native debugger beside it. Started as a program, its pytest
        // script went to lldb, "not a valid executable".)
        const std::string f = pane_ && pane_->doc ? pane_->doc->ed.path : std::string();
        const std::string leaf = f.substr(f.rfind('/') + 1);
        if (leaf.ends_with(".py") && (leaf.starts_with("test_") || leaf.ends_with("_test.py") || leaf == "conftest.py")) {
            dbg().debug_mixed_arm();
            command_by_title("Debug the test at the cursor");
            return;
        }
        dbg().debug_mixed_start();
    });
    cmds.own("Show the signals the debugger stops at", {}, [this] { dbg().debug_signals_open(); });
    cmds.own("Stop at sanitizer reports (on or off)", {}, [this] { dbg().debug_sanitizer_toggle(); });
    cmds.own("Hold the other threads while stepping (on or off)", {}, [this] { dbg().debug_freeze_toggle(); });
    cmds.own("Run the program under Valgrind's memcheck", {}, [this] { py_tools().valgrind_run(); });
    cmds.own("Run the program under a Valgrind tool\xE2\x80\xA6", {}, [this] { py_tools().valgrind_choose(); });
    cmds.own("Show what this process is doing\xE2\x80\xA6", {}, [this] { dbg().debug_pyspy_pick(); });
    cmds.own("Debug each MPI rank", {}, [this] { dbg().debug_ranks(); });
    cmds.own("Compare a variable across the MPI ranks\xE2\x80\xA6", {}, [this] { mpi_values().ask(); });
    cmds.own("Pause every MPI rank", {}, [this] { mpi_values().pause(); });
    cmds.own("Continue every MPI rank", {}, [this] { mpi_values().go_on(); });
    cmds.own("Run an MPI program, its output by rank\xE2\x80\xA6", {}, [this] { mpi().run(false); });
    cmds.own("Record where the MPI ranks wait\xE2\x80\xA6", {}, [this] { mpi().run(true); });
    cmds.own("Show where the MPI ranks wait", {}, [this] { mpi_map().show(); });
    cmds.own("Show the MPI ranks' output", {}, [this] { mpi().show(); });
    cmds.own("Split this output by MPI rank", {}, [this] { mpi().split_front(); });
    cmds.own("Stop the MPI run", {}, [this] { mpi().stop(); });
    cmds.own("Attach to the running board", {}, [this] { dbg().debug_board(true); }).needs |= kNeedMcu | kNeedReady;
    cmds.own("Debug a core file\xE2\x80\xA6", {}, [this] { dbg().debug_core_pick(); });
    cmds.own("Record the program with rr", {}, [this] { dbg().debug_rr_record(); });
    cmds.own("Replay an rr recording\xE2\x80\xA6", {}, [this] { dbg().debug_rr_pick(); });
    // (The forward keys with Shift, or Ctrl and Shift where Shift is taken already.)
    cmds.own("Step back (rr)", {key(SDLK_F10, kS)}, [this] { dbg().debug_reverse("next"); });
    cmds.own("Step back into (rr)", {key(SDLK_F7, kS)}, [this] { dbg().debug_reverse("step"); });
    cmds.own("Step back out of the function (rr)", {key(SDLK_F11, kC | kS)}, [this] { dbg().debug_reverse("finish"); });
    cmds.own("Continue backwards (rr)", {key(SDLK_F5, !mac_keys() ? kC : kC | kS)},  // (Ctrl+F5 where Ctrl+Shift+F5 is Restart debugging)
        [this] { dbg().debug_reverse("continue"); });
    // Questions asked of a recording (an rr replay, or gdb's own record).
    cmds.own("Record the run from here, to step back (on or off)", {}, [this] { dbg().debug_record_toggle(); });
    cmds.own("Where did this value come from?", {}, [this] {
        const std::string expr = notebooks().expr_at_cursor();
        if (!expr.empty()) return dbg().debug_origin(expr);
        find_choose(kFindInput, "Where did this come from", {}, [this](const std::string& e) { dbg().debug_origin(e); });
    });
    cmds.own("Run the logpoint over the whole recording", {}, [this] { dbg().debug_sweep_at_cursor(); });
    cmds.own("Open the logpoint's hits as a table", {}, [this] { dbg().debug_hits_open(); });
    cmds.own("Record the program until it fails (rr chaos mode)", {}, [this] { dbg().debug_until_fails(static_cast<u32>(cfg_.test_repeat)); });
    cmds.own("Stop at the first NaN (on or off)", {}, [this] { dbg().debug_nan_toggle(); });
    cmds.own("Break at a function\xE2\x80\xA6", {}, [this] { dbg().debug_break_function(); });
    cmds.own("Start another debugging session", {}, [this] { dbg().debug_start_another(); });
    cmds.own("Run to the cursor", {key(SDLK_F10, kC)}, [this] { dbg().debug_run_to_cursor(); });
    cmds.own("Jump to the cursor's line", {}, [this] { dbg().debug_jump_to_cursor(); });
    cmds.own("Show the disassembly", {}, [this] { dbg().debug_disasm_open(); });
    cmds.own("Show the debugger's log", {}, [this] { dbg().debug_log_open(); });
    cmds.own("Show the GPU's waves", {}, [this] { dbg().debug_waves_open(); }).needs |= kNeedGpu;
    cmds.own("Show the GPU's vector registers", {}, [this] { dbg().debug_vregs_open(); }).needs |= kNeedGpu;
    cmds.own("Show a value in each GPU lane\xE2\x80\xA6", {}, [this] { dbg().debug_lanevals_open(); }).needs |= kNeedGpu;
    cmds.own("Show the GPU's dispatches", {}, [this] { dbg().debug_disp_open(); }).needs |= kNeedGpu;
    cmds.own("Stop when a HIP or CUDA call fails (on or off)", {}, [this] { dbg().debug_toggle_gpu_errors(); }).needs |= kNeedGpu;
    cmds.renamed("Stop when a HIP call fails (on or off)", "Stop when a HIP or CUDA call fails (on or off)");
    cmds.own("Show the fault report", {}, [this] { dbg().debug_fault_open(); }).needs |= kNeedMcu;
    cmds.own("Show the peripherals", {}, [this] { debug().periph_open(); }).needs |= kNeedMcu;
    cmds.own("Watch live\xE2\x80\xA6", {}, [this] { dbg().debug_live_add(); });
    cmds.own("Probe this (its value beside the code while the board runs)", {}, [this] { debug().probe_here(); }).needs |= kNeedMcu;
    cmds.own("Remove the probes", {}, [this] { dbg().debug_probes_clear(); }).needs |= kNeedMcu;
    cmds.own("Show the live watch", {}, [this] { dbg().debug_live_open(); });
    cmds.own("Plot the live watch (or stop plotting it)", {}, [this] { dbg().debug_live_plot(); });
    cmds.own("Set the live watch's trigger\xE2\x80\xA6", {}, [this] { dbg().debug_live_trigger(); });
    cmds.own("Show memory at\xE2\x80\xA6", {}, [this] { dbg().debug_memory_pick(); });
    cmds.own("Next page of memory", {}, [this] { dbg().debug_memory_page(1); });
    cmds.own("Previous page of memory", {}, [this] { dbg().debug_memory_page(-1); });
    cmds.own("Write to memory at the cursor\xE2\x80\xA6", {}, [this] { dbg().debug_memory_write(); });
    cmds.own("Show the memory as\xE2\x80\xA6", {}, [this] { dbg().debug_memory_type(); });
    cmds.own("Show memory as a picture\xE2\x80\xA6", {}, [this] { dbg().debug_memory_as(true); });
    cmds.own("Show memory as a table\xE2\x80\xA6", {}, [this] { dbg().debug_memory_as(false); });
    cmds.own("Show memory as bytes or words\xE2\x80\xA6", {}, [this] { dbg().debug_memory_units(); });
    cmds.own("Save the memory shown\xE2\x80\xA6", {}, [this] { dbg().debug_memory_save(); });
    cmds.own("Show the disassembly at\xE2\x80\xA6", {}, [this] { dbg().debug_disasm_at(); });
    // (The commands blit gives F5 to F7, F10 and F11: App::debug_step_key.)
    for (size_t i = first; i < cmds.list.all.size(); ++i)
        for (const Chord& ch : cmds.list.all[i].keys)
            if (ch.key == SDLK_F5 || ch.key == SDLK_F6 || ch.key == SDLK_F7 || ch.key == SDLK_F10 || ch.key == SDLK_F11) cmds.list.all[i].steps = true;
}

// The side panel's Debug tab: the session, its threads, stack, values and
// breakpoints (debugger.cpp draws it).
void App::panel_show_debug() { panel_show_named("Debug"); }

BLIT_PANEL(Debug, 500) {
    tab.icon = 0xF188;  // (a bug)
    tab.mark = "D";
    tab.program = true;  // (it offers the program the build made)
    // (It shows the run configuration's board too: the build's generation changes with it.)
    tab.gen = [this] { return std::array<u64, 2>{debug_gen_, build_counts_.gen}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return dbg().debug_panel_key(k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        dbg().debug_panel_click(row, col, b);
        return true;
    };
    tab.wheel = [this](float dy) { dbg().debug_panel_wheel(dy); };
    tab.draw = [this](PanelDraw& d) { dbg().debug_panel_draw(d.box, d.focus); };
    tab.palette = [this](float (&out)[32][4]) { value_palette(out); };  // (its values each in their kind's ink)
}

}  // namespace blit

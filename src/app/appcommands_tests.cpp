// The tests' and the profiler's commands, and their side panel tabs.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "apppanel.hpp"
#include "appcmdbench.hpp"
#include "appcounters.hpp"
#include "appcoz.hpp"
#include "appheapmap.hpp"
#include "appcpp.hpp"
#include "applibfuzz.hpp"
#include "appmutation.hpp"
#include "appprofile.hpp"
#include "appprojbox.hpp"
#include "appspec.hpp"
#include "appspecrun.hpp"
#include "apptest.hpp"
#include "apptestgolden.hpp"

namespace blit {

BLIT_COMMANDS(Tests, 2100) {
    cmds.own("Run mutation testing (mutmut, mull)", {}, [this] { mutation().run(); });
    cmds.own("Show a mutation report (Stryker, mull)", {}, [this] { mutation().report_open(); });
    cmds.own("Read test results from a JUnit report\xE2\x80\xA6", {}, [this] { testing().junit_pick(); });
    cmds.own("Fuzz a target\xE2\x80\xA6", {}, [this] { libfuzz().pick(); });
    cmds.own("Debug a fuzzing crash\xE2\x80\xA6", {}, [this] { libfuzz().debug(); });
    cmds.own("Check the specification", {}, [this] { specs().check(false); });
    cmds.own("Check the specification with\xE2\x80\xA6", {}, [this] { specs().check(true); });
    cmds.own("Stop the specification's check", {}, [this] { specs().stop(); });
    cmds.own("Show what the specification's check found", {}, [this] { specs().show(); });
    cmds.own("Draw the specification's counterexample", {}, [this] { specs().diagram(); });
    cmds.own("Write a TLC configuration for this module", {}, [this] { specs().configure(); });
    cmds.own("Check a log, trace or waves against the specification", {}, [this] { spec_runs().check(false); });
    cmds.own("Choose a log, trace or waves to check against the specification\xE2\x80\xA6", {}, [this] { spec_runs().check(true); });
    cmds.own("Write a steps file for this specification", {}, [this] { spec_runs().write_steps(); });
    cmds.own("Test on each save", {}, [this] { testing().on_save_toggle(); });
    cmds.own("Run the tests", {}, [this] { testing().run({}); });
    cmds.own("Run the failed tests again", {}, [this] { testing().run_failed(); });
    cmds.own("Run the tests the change touches", {}, [this] { testing().run_touched(); });
    cmds.own("Run the tests with coverage", {}, [this] { testing().run({}, true); });
    cmds.own("Show or hide coverage", {}, [this] { testing().coverage_toggle(); });
    cmds.own("Locate the fault (each test alone, with coverage)", {}, [this] { testing().locate_fault(); });
    cmds.own("Show the lines only this test runs\xE2\x80\xA6", {}, [this] { testing().feature_lines(); });
    cmds.own("Show the property-based tests' statistics", {}, [this] { testing().hypothesis_show(); });
    cmds.own("Replay the property's failing case", {}, [this] { testing().property_replay(false); });
    cmds.own("Debug the property's failing case", {}, [this] { testing().property_replay(true); });
    cmds.own("Save the failing case as an example", {}, [this] { testing().property_save(); });
    cmds.own("Show the tests' fixtures", {}, [this] { testing().fixtures_show(); });
    cmds.own("Reduce this failure\xE2\x80\xA6", {}, [this] { testing().reduce(); });
    cmds.own("Load coverage from a file\xE2\x80\xA6", {}, [this] { cpp_depth().coverage_pick(); });
    cmds.own("Run the test at the cursor", {}, [this] { testing().run_here(); });
    cmds.own("Run the tests in this file", {}, [this] { testing().run_around(false); });
    cmds.own("Run the tests in this class", {}, [this] { testing().run_around(true); });
    cmds.own("Run the test many times\xE2\x80\xA6", {}, [this] { testing().many_times(); });
    for (const char* was : {"Run the test until it fails", "Stress the test\xE2\x80\xA6", "Record the test until it fails (rr chaos mode)", "Record the program until it fails (rr chaos mode)"}) cmds.renamed(was, "Run the test many times\xE2\x80\xA6");
    cmds.own("Go to the line where the test failed", {}, [this] { testing().failure_line(); });
    cmds.own("Show the test's failure", {}, [this] { testing().failure_chosen(); });
    cmds.own("Review the changed expected files", {}, [this] { testing().golden_review(); });
    cmds.own("Accept this expected change", {}, [this] { testing().golden().decide_here(true); });
    cmds.own("Reject this expected change", {}, [this] { testing().golden().decide_here(false); });
    cmds.own("Accept every expected change", {}, [this] { testing().golden().decide(-1, -1, true); });
    cmds.own("Reject every expected change", {}, [this] { testing().golden().decide(-1, -1, false); });
    cmds.own("Undo the last expected change", {}, [this] { testing().golden().undo(); });
    cmds.own("Show what the hardware tests measured", {}, [this] { testing().hardware_show(); });
    cmds.own("Debug the test at the cursor", {}, [this] { testing().debug_here(); });
    cmds.own("Look for the tests again", {}, [this] { testing().find(); });
    cmds.own("Show the test's waves", {}, [this] { testing().waves_chosen(); }).needs |= kNeedHdl;
    cmds.own("Show Tests", {key(SDLK_J, kP | kS)}, [this] {
        if (!panel_px()) panel_toggle();
        panel_show_tests();
    });
}

BLIT_COMMANDS(Profile, 2150) {
    cmds.own("Show the values beside the function (projection boxes)", {}, [this] { proj_boxes().toggle(); });
    cmds.own("Compare with a profile\xE2\x80\xA6", {}, [this] { profiling().prof_compare_pick(); });
    cmds.own("Export the profile\xE2\x80\xA6", {}, [this] { profiling().prof_export(); });
    cmds.own("Open a profile\xE2\x80\xA6", {}, [this] { profiling().prof_open_pick(); });
    cmds.own("Open a trace\xE2\x80\xA6", {}, [this] { profiling().trace_pick(); });
    cmds.own("Show the trace's calls between modules\xE2\x80\xA6", {}, [this] { profiling().trace_calls_pick(); });
    cmds.own("Show where the GPU's waves waited", {}, [this] { profiling().trace_waits(); });
    cmds.own("Show the trace's GPU memory", {}, [this] { profiling().trace_memory(); }).needs |= kNeedGpu;
    cmds.own("Show the GPU's memory at the trace's cursor as a map", {}, [this] { heap_map().trace(); }).needs |= kNeedGpu;
    cmds.own("Show the trace's copies that could overlap with work", {}, [this] { profiling().trace_copies(); }).needs |= kNeedGpu;
    cmds.own("Show what the trace's GPUs sent each other", {}, [this] { profiling().trace_traffic(); }).needs |= kNeedGpu;
    cmds.own("Trace a command's system calls\xE2\x80\xA6", {}, [this] { profiling().systrace_pick(); });
    cmds.own("Trace a running program's system calls\xE2\x80\xA6", {}, [this] { profiling().systrace_attach_pick(); });
    cmds.own("Plot a bpftrace program's numbers\xE2\x80\xA6", {}, [this] { profiling().bpftrace_pick(); });
    cmds.own("Record a profile of the Profile tab's program", {}, [this] {
        Commands::show_tab(*this, Commands::kProfile, false);
        profiling().prof_record();
    });
    cmds.own("Record a memory profile of the Profile tab's program", {}, [this] {
        Commands::show_tab(*this, Commands::kProfile, false);
        profiling().prof_set("kind", "memory");
        profiling().prof_record();
    });
    cmds.own("Record a profile of the Profile tab's program's waiting", {}, [this] {
        Commands::show_tab(*this, Commands::kProfile, false);
        profiling().prof_set("kind", "waiting");
        profiling().prof_record();
    });
    cmds.own("Time each line of a Python program (line_profiler)", {}, [this] { profiling().prof_python("lines"); });
    cmds.own("Trace a Python program's calls (VizTracer)", {}, [this] { profiling().prof_python("calls"); });
    cmds.own("Show what a Python program's threads wait for (the interpreter lock)", {}, [this] { profiling().prof_python("waiting"); });
    cmds.own("Show what a Python program keeps, and its reference cycles", {}, [this] { profiling().prof_python("objects"); });
    cmds.own("Run the program with a live heap map\xE2\x80\xA6", {}, [this] { heap_map().run_ask(); });
    cmds.own("Compare with another heap map\xE2\x80\xA6", {}, [this] { heap_map().compare(); });
    cmds.own("Attach the profiler to a running program\xE2\x80\xA6", {}, [this] { profiling().prof_attach_pick(); });
    cmds.own("Profile with Coz: which lines would speed the program up (causal profiling)\xE2\x80\xA6", {}, [this] { coz().profile(); });
    cmds.own("Benchmark commands\xE2\x80\xA6", {}, [this] { cmd_bench().ask(); });
    cmds.own("Benchmark the same commands again", {}, [this] { cmd_bench().again(); });
    cmds.own("Show the last benchmark of commands", {}, [this] { cmd_bench().show_last(); });
    cmds.own("Open a Coz profile\xE2\x80\xA6", {}, [this] { coz().open_pick(); });
    cmds.own("Count the Profile tab's program's events (perf stat)", {}, [this] { profiling().prof_stat(); });
    cmds.own("Measure the Profile tab's program's energy (RAPL)", {}, [this] { profiling().prof_energy(); });
    cmds.own("Show where the Profile tab's program's pipeline slots go (top-down)", {}, [this] { profiling().prof_topdown(); });
    cmds.own("Count the Profile tab's program by a group of CPU counters (LIKWID, perf)\xE2\x80\xA6", {}, [this] { counters().groups(); });
    cmds.own("Place the Profile tab's program on the CPU's roofline", {}, [this] { counters().roofline(); });
    cmds.own("Measure the CPU's roofline ceilings again", {}, [this] { counters().roofline(true); });
    cmds.own("Show the cache lines the Profile tab's program's threads contend for (perf c2c)", {}, [this] { counters().contention(); });
    cmds.own("Hide the contended cache lines' marks", {}, [this] { counters().contention_off(); });
    cmds.own("Show which memory node each allocation of the Profile tab's program lands on", {}, [this] { counters().places(); });
    cmds.own("Show the profile's OpenMP regions", {}, [this] { profiling().prof_openmp(); });
    cmds.own("Show the CPU topology", {}, [this] { profiling().cpu_topology(); });
    cmds.own("Show the profiled function's instructions by cost", {}, [this] { profiling().prof_insns(); });
    cmds.own("Stop recording", {}, [this] { profiling().prof_stop(); });
    cmds.own("Show or hide inline performance labels", {}, [this] { profiling().prof_toggle_labels(); });
    cmds.sent("Zoom the flame graph into the chosen function", {key(SDLK_SPACE)});
    cmds.sent("Zoom the flame graph out", {key(SDLK_ESCAPE)});
}

// The side panel's Profile tab: the profiler's runs and what they found.
void App::panel_show_profile() { panel_show_named("Profile"); }

BLIT_PANEL(Profile, 400) {
    tab.icon = 0xF080;  // (a chart)
    tab.mark = "P";
    tab.program = true;  // (it offers the program the build made)
    tab.gen = [this] { return std::array<u64, 2>{prof_gen_, 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return profiling().prof_panel_key(k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        profiling().prof_panel_click(row, col, b);
        return true;
    };
    tab.draw = [this](PanelDraw& d) { profiling().prof_panel_draw(d.box, d.focus); };
}

// The side panel's Tests tab: the project's tests, and how they went.
void App::panel_show_tests() { panel_show_named("Tests"); }

BLIT_PANEL(Tests, 700) {
    tab.icon = 0xF0C3;  // (a flask)
    tab.mark = "T";
    tab.gen = [this] { return std::array<u64, 2>{testing().shown_gen(), 0}; };
    tab.key_first = [this](const SDL_KeyboardEvent& k) { return k.key == SDLK_ESCAPE && testing().panel_key(k); };  // (filtered: all shown again; then the panel's own Esc)
    tab.key = [this](const SDL_KeyboardEvent& k) { return testing().panel_key(k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        testing().panel_click(row, col, b);
        return true;
    };
    tab.draw = [this](PanelDraw& d) { testing().panel_draw(d.box, d.focus); };
}

}  // namespace blit

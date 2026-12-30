// RTL and its testbench debugged line by line: "Debug the simulation line by
// line…" runs the active configuration of .blit/sim.json in the debugger
// through blit's own debug adapter (blit --sim-dap, simdap.cpp), whichever
// simulator it names. The breakpoints, the steps, the variables, the
// call stack and the threads (the design's processes) are the Debug tab's
// as any program's are; what is of a simulation alone is here: a step to
// the next edge of the clock, and the waves kept at where it has stopped.
#include "appsimdebug.hpp"

#include "cosim.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "svconfig.hpp"
#include "wavefollow.hpp"

namespace blit {

namespace {
constexpr double kBeforeNs = 400;  // of the waves shown before the first stop: forty clocks of 10 ns
}

SimDebugFeature::SimDebugFeature(BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools, DebugAccess& debug)
    : debug_(debug), docs_(docs), status_(status), workspace_(workspace), build_(build), follow_(std::make_unique<WaveFollow>(docs, layout, panels, hdl_tools, kBeforeNs)) {}
SimDebugFeature::~SimDebugFeature() = default;

void SimDebugFeature::ask() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    if (is_remote(*root)) return status_.notify("Debugging a simulation: a project on this machine, for now", 1);
    std::string text, why;
    SimConfigs all;
    const SimConfig* c = nullptr;
    if (!fs_read(*root + "/.blit/sim.json", &text)) why = "no .blit/sim.json";
    else if (sim_configs_read(text, &all, &why) && !(c = sim_config_find(all))) why = "No configurations";
    if (!c) return status_.notify(why + ": \"Edit the simulation configurations\" makes one", 1);
    status_.ask("Debug " + c->name + ": the test and the seed (both may be left out)", typed_, [this, root = *root](const std::string& typed) {
        typed_ = typed;
        const std::string words(str_trim(typed));
        const size_t sp = words.find(' ');
        start(root, words.substr(0, sp), sp == std::string::npos ? std::string() : std::string(str_trim(words.substr(sp))));
    });
}

bool SimDebugFeature::start_here() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root) || !hdl_source_name(docs_.front_path()) || fs_kind(*root + "/.blit/sim.json") != 1) return false;
    start(*root, {}, {});
    return true;
}

void SimDebugFeature::start(const std::string& root, const std::string& test, const std::string& seed) {
    // (One that cannot be read is not run: the adapter says why.)
    std::string text, why;
    SimConfigs all;
    if (fs_read(root + "/.blit/sim.json", &text) && sim_configs_read(text, &all, &why))
        if (const SimConfig* c = sim_config_find(all); c && !build_.trusted_to_run(root, c->name, sim_config_runs(*c))) return;
    follow_->fresh({});
    making_ = false;
    debug_.debug_sim(root, "{\"root\":" + json::quoted(root) + ",\"test\":" + json::quoted(test) + ",\"seed\":" + json::quoted(seed) + "}",
                     [this](u64 ps, const std::string& waves, bool making) { stopped(ps, waves, making); });
}

void SimDebugFeature::step_clock() {
    if (!debug_.debug_simulation()) return status_.notify("No simulation is being debugged: \"Debug the simulation line by line\xE2\x80\xA6\" starts one", 1);
    debug_.debug_command("blitStepClock");
}

// Told before each of its stops, and again once waves made apart are there.
void SimDebugFeature::stopped(u64 ps, const std::string& waves, bool making) {
    making_ = making;
    if (waves.empty()) return;
    if (follow_->path() != waves) follow_->fresh(waves);
    follow_->stopped(ps);
    waves_read();
}

void SimDebugFeature::waves_read() {
    if (follow_->read()) status_.redraw();
}

bool SimDebugFeature::busy() const { return follow_->placing() || (making_ && debug_.debug_simulation()); }

std::string SimDebugFeature::dump() const {
    const std::string& p = follow_->path();
    return "simulation debugged: waves " + (p.empty() ? std::string("none") : p.substr(p.rfind('/') + 1)) + (follow_->ps() ? " at " + cosim_time_text(follow_->ps()) : std::string());
}

}  // namespace blit

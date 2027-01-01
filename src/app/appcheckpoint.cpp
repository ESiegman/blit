// A simulation run with checkpoints. "Run the simulation with checkpoints…"
// asks when, and runs the project's active configuration (.blit/sim.json),
// or with none the testbench in front, from the start, the design's state
// saved at each of those times (simcheckpoint.hpp says how; the simulators
// it does it in are a table there). After a change to the design "Restart
// the simulation from the checkpoint before the cursor" runs the changed
// design from the last one before the waves' cursor: the waves are the kept
// run's until then and the new ones after, compared with those shown
// before, so that what the change changed is marked. A change that a saved
// state does not outlive (checkpoint_change), and a simulator that finds
// out that it does not (status 97), make it a run from the start, and why
// is said. While "Rerun the simulation on each save" is on, a save does the
// same. All of a run is in .blit/checkpoints/NAME.
#include "appcheckpoint.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <utility>
#include <vector>

#include "checkpointdesign.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "simcheckpoint.hpp"
#include "svconfig.hpp"
#include "trust.hpp"
#include "vcdsplice.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr size_t kMostSource = 32u << 20, kMostWaves = size_t{4} << 30;

bool read_source(const std::string& path, std::string* text) { return fs_kind(path) == 1 && fs_read(path, text, kMostSource); }

FileListIo here_io() {
    return {read_source, [](const std::string& path, bool dir) { return fs_kind(path) == (dir ? 2 : 1); },
            [](const std::string& name) { const char* v = std::getenv(name.c_str()); return std::string(v ? v : ""); }};
}

std::string slurp(const std::string& path, size_t most = kMostSource) {
    std::string s;
    if (fs_kind(path) != 1 || !fs_read(path, &s, most)) s.clear();
    return s;
}

std::string line_of(std::string s) {
    s.resize(std::min(s.find('\n'), s.size()));
    return s;
}

bool put(const std::string& path, std::string_view text, std::string* why) {
    std::string had;
    if (fs_kind(path) == 1 && fs_read(path, &had, kMostWaves) && had == text) return true;  // (as it was: a build does it no more)
    return fs_mkdirs(path.substr(0, path.rfind('/')), why) && fs_write(path, text, why);
}

void gone(const std::string& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);  // (not there: as wanted)
}

// The checkpoints in a run's folder, in the order of their times.
std::vector<CheckpointSaved> saved_in(const std::string& dir) {
    std::vector<CheckpointSaved> out;
    for (const FsEntry& e : fs_list(dir + "/run")) {
        CheckpointSaved s{e.name, 0};
        if (!e.dir && e.name.starts_with("state-") && e.name.ends_with(".txt") && checkpoint_saved_read(slurp(dir + "/run/" + e.name, size_t{1} << 30), &s.fs)) out.push_back(std::move(s));
    }
    std::ranges::sort(out, {}, &CheckpointSaved::fs);
    return out;
}

}  // namespace

struct CheckpointFeature::CheckpointUi {
    int working = 0;     // (a run under way, from its sources read to its waves shown)
    bool again = false;  // (a save came meanwhile)
    std::string name, dir;  // the last run's
};

// A run, from what is to be simulated to what came of it.
struct CheckpointFeature::Ready {
    SimConfig config;
    bool own = false;  // (it is .blit/sim.json's, or has options from there)
    FileList list;
    std::string root, dir, from, times;  // (from: a checkpoint's file; times: as they were typed)
    CheckpointSources sources;
    CheckpointDesign design;
    CheckpointRun run;
    CheckpointPage page;
    std::vector<CheckpointSaved> saved;  // (there are, when it starts)
    std::optional<u64> check;            // (a restarted run's checkpoint: that run is compared with this one from there on)
    std::string waves, problem;
};

CheckpointFeature::CheckpointFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), ui_(std::make_unique<CheckpointUi>()) {}
CheckpointFeature::~CheckpointFeature() = default;

bool CheckpointFeature::busy() const { return ui_->working != 0; }

// ---- what is to be simulated ----

// The project's active configuration, else the testbench in front.
bool CheckpointFeature::find(Ready* r, bool said) {
    auto no = [&](const std::string& why) {
        if (said) status_.notify(why, 1);
        return false;
    };
    if (const std::string* root = workspace_.open_folder()) {
        r->root = *root;
        if (const SimConfigs* all = is_remote(*root) ? nullptr : hdl_tools_.sim_configs(*root))
            if (const SimConfig* c = sim_config_find(*all); c && !(c->files.empty() && c->filelists.empty())) r->config = *c, r->own = true;
    }
    if (r->config.tool.empty() && !hdl_tools_.testbench_in_front(&r->config, &r->root))
        return no("Open a testbench (a Verilog module with no ports), or a project with a simulation configuration (.blit/sim.json)");
    r->own = !r->config.options.empty() || r->own;
    if (is_remote(r->root)) return no("A simulation with checkpoints runs on this machine, for now: the project is on another");
    const SimConfig& c = r->config;
    if (!checkpoint_simulator(c.tool)) return no("Checkpoints are saved in " + checkpoint_simulators() + ", and " + c.name + " is simulated by " + std::string(sim_tool_name(c.tool)));
    r->dir = r->root + "/.blit/checkpoints/" + c.name;
    return true;
}

// Its sources read and its design told from its testbench, on a worker.
void CheckpointFeature::prepare(bool said, std::function<void(ReadyPtr)> then) {
    if (busy()) {
        if (said) status_.notify("The simulation with checkpoints is still running", 1);
        return;
    }
    auto r = std::make_shared<Ready>();
    if (!find(r.get(), said)) return;
    const SimConfig& c = r->config;
    const std::string program(sim_tool_program(c.tool));
    if (c.bin.empty() ? Lsp::find_program(program).empty() : fs_kind(c.bin + "/" + program) != 1)
        return status_.notify_act(c.name + " is simulated by " + std::string(sim_tool_name(c.tool)) + ", and " + program + " is not " + (c.bin.empty() ? "on the PATH" : "in " + c.bin), 1, "Install",
                                  [this, program] { status_.install_offer(program, ""); });
    ui_->name = c.name, ui_->dir = r->dir;
    ++ui_->working;
    tasks_.job([this, r, then = std::move(then)](std::stop_token) -> std::function<void()> {
        r->list = sim_config_list(r->config, r->root, here_io());
        r->sources = checkpoint_sources(r->list, r->root, read_source);
        r->design = checkpoint_design(r->sources, r->config.top, checkpoint_defines(r->config, r->list));
        r->times = line_of(slurp(r->dir + "/times.txt"));
        r->saved = saved_in(r->dir);
        return [this, r, then] {
            --ui_->working;
            for (const FileListProblem& p : r->list.problems)
                if (!p.warning) status_.notify(p.list.substr(p.list.rfind('/') + 1) + ":" + std::to_string(p.line) + ": " + p.message, 1);
            r->page.name = r->config.name;
            r->page.simulator = std::string(sim_tool_name(r->config.tool));
            r->page.cautions = r->design.cautions;
            for (const CheckpointCut& cut : r->design.cuts) r->page.cuts.push_back(cut.in + "." + cut.name + " (" + cut.module + ")");
            then(r);
        };
    });
}

// ---- the commands ----

void CheckpointFeature::run() {
    prepare(true, [this](const ReadyPtr& r) {
        status_.ask("Save checkpoints of " + r->config.name + " (every 10us, or at: 1us 2.5us)", r->times.empty() ? "every 10us" : r->times, [this, r](const std::string& typed) -> std::string {
            CheckpointTimes times;
            std::string why;
            if (!checkpoint_times_read(typed, &times, &why)) return why;
            r->times = typed;
            if (busy()) return status_.notify("The simulation with checkpoints is still running", 1), std::string();
            record(r);
            return {};
        });
    });
}

void CheckpointFeature::restart() { before_cursor(false); }

// From the last checkpoint before the waves' cursor. A save's: with none, a run from the start.
void CheckpointFeature::before_cursor(bool saved) {
    prepare(!saved, [this, saved](const ReadyPtr& r) {
        if (saved && r->own && folder_held_back(r->root)) return;  // (a save does not ask to trust the folder)
        if (r->times.empty()) return status_.notify("No checkpoints of " + r->config.name + " yet: \"Run the simulation with checkpoints\xE2\x80\xA6\" saves them", 1);
        u64 fs = 0;
        for (const WaveView* v : hdl_tools_.wave_views(false))
            if (double ns = 0; WaveTabs::path(*v) == r->dir + "/waves.vcd" && WaveTabs::unit_ns(*v, &ns)) fs = static_cast<u64>(static_cast<double>(WaveTabs::cursor_time(*v)) * ns * 1e6 + 0.5);
        if (const CheckpointSaved* s = checkpoint_before(r->saved, fs)) return from(r, s->file);
        if (!saved && !r->saved.empty()) return choose();
        r->page.whole = r->saved.empty() ? "it has no checkpoint" : "there is no checkpoint before the waves' cursor";
        record(r);
    });
}

void CheckpointFeature::choose() {
    prepare(true, [this](const ReadyPtr& r) {
        if (r->saved.empty()) return status_.notify("No checkpoints of " + r->config.name + " yet: \"Run the simulation with checkpoints\xE2\x80\xA6\" saves them", 1);
        std::vector<std::string> rows;
        for (const CheckpointSaved& s : r->saved) rows.push_back(checkpoint_time_text(s.fs));
        status_.choose("Restart " + r->config.name + " from the checkpoint at", std::move(rows), [this, r](int i) {
            if (i >= 0 && static_cast<size_t>(i) < r->saved.size() && !busy()) from(r, r->saved[static_cast<size_t>(i)].file);
        });
    });
}

void CheckpointFeature::show() {
    Ready r;
    if (!find(&r, true)) return;
    const std::string page = slurp(r.dir + "/page.md");
    if (page.empty()) return status_.notify("No checkpoints of " + r.config.name + " yet: \"Run the simulation with checkpoints\xE2\x80\xA6\" saves them", 1);
    panels_.open_page("Checkpoints: " + r.config.name, page);
}

// The run that is shown, one from a checkpoint, against a run of the same sources from the start.
void CheckpointFeature::check() {
    prepare(true, [this](const ReadyPtr& r) {
        CheckpointRestored restored;
        if (!checkpoint_restored_read(slurp(r->dir + "/run/restored.txt"), &restored)) return status_.notify(r->config.name + " was not run from a checkpoint last: there is nothing to check", 1);
        if (slurp(r->dir + "/shown.txt", size_t{1} << 30) != checkpoint_pack(r->sources)) return status_.notify("The sources have changed since " + r->config.name + " was restarted: restart it again, then check it", 1);
        std::error_code ec;
        std::filesystem::copy_file(r->dir + "/waves.vcd", r->dir + "/checked.vcd", std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) return status_.notify("Could not keep the restarted run's waves: " + ec.message(), 1);
        r->check = restored.fs;
        record(r);
    });
}

// ---- a run ----

void CheckpointFeature::record(const ReadyPtr& r) {
    r->from.clear();
    r->page.restored.reset();
    launch(r);
}

// From a checkpoint, if the change since leaves it good.
void CheckpointFeature::from(const ReadyPtr& r, const std::string& state) {
    r->from = state;
    ++ui_->working;
    tasks_.job([this, r](std::stop_token) -> std::function<void()> {
        const CheckpointDesign was = checkpoint_design(checkpoint_unpack(slurp(r->dir + "/design.txt", size_t{1} << 30)), r->config.top, checkpoint_defines(r->config, r->list));
        CheckpointChange& c = r->page.change;
        c = checkpoint_change(was, r->design, r->root);
        CheckpointRun now;
        std::string why;
        if (checkpoint_run(r->config, r->list, r->design, r->root, r->dir, {}, r->from, &now, &why) && now.config != slurp(r->dir + "/config.txt")) c.any = true, c.unsafe = "the simulation's configuration has changed";
        return [this, r] {
            --ui_->working;
            const CheckpointChange& change = r->page.change;
            if (!change.any && fs_kind(r->dir + "/run/restored.txt") != 1) return status_.notify("Nothing in " + r->config.name + " has changed since the run its checkpoints are of");
            if (change.unsafe.empty()) return launch(r);
            r->page.whole = change.unsafe;
            status_.notify("The checkpoint is of no use now: " + change.unsafe + ". Running " + r->config.name + " from the start");
            record(r);
        };
    });
}

void CheckpointFeature::launch(const ReadyPtr& r) {
    CheckpointTimes times;
    std::string why;
    if (r->from.empty() && !checkpoint_times_read(r->times, &times, &why)) return status_.notify(why, 1);
    if (r->own && !build_.trusted_to_run(r->root, r->config.name, sim_config_runs(r->config))) return;
    if (!checkpoint_run(r->config, r->list, r->design, r->root, r->dir, times, r->from, &r->run, &why)) return status_.notify(r->config.name + ": " + why, 1);
    if (r->from.empty() && r->design.cuts.empty()) status_.notify(r->config.name + " runs with no checkpoints: nothing in it can be saved (" + r->design.why + ")", 1);
    bool ok = put(r->root + "/.blit/checkpoints/.gitignore", "*\n", &why);
    for (const auto& [name, text] : r->run.files) ok = ok && put(r->dir + "/" + name, text, &why);
    if (!ok) return status_.notify("Could not write " + r->dir + ": " + why, 1);
    for (const char* f : {"raw.vcd", "restored.txt", "unusable.txt"}) gone(r->dir + "/run/" + f);  // (so what is there after it is this run's)
    ++ui_->working;
    const std::string title = r->from.empty() ? "Simulation with checkpoints: " + r->config.name : "Simulation from a checkpoint: " + r->config.name;
    tasks_.run_command(r->root, sim_prepared(sim_prepare_command(r->config, program_path()), "sh " + sh_word(r->run.build) + " && sh " + sh_word(r->run.run)), title, [this, r](int status) { ended(r, status); });
}

void CheckpointFeature::ended(const ReadyPtr& r, int status) {
    if (status == kCheckpointUnusable && !r->from.empty()) {
        --ui_->working;
        r->page.whole = line_of(slurp(r->dir + "/run/unusable.txt"));
        status_.notify("The checkpoint is of no use now: " + r->page.whole + ". Running " + r->config.name + " from the start");
        return record(r);
    }
    // (What is on show is kept to compare the new waves with, as a rerun on save keeps it.)
    tasks_.job([this, r, status](std::stop_token) -> std::function<void()> {
        const std::string raw = slurp(r->dir + "/run/raw.vcd", kMostWaves);
        const bool whole = r->from.empty();
        CheckpointPage& page = r->page;
        page.saved = r->saved = saved_in(r->dir);
        CheckpointRestored restored;
        if (!whole && checkpoint_restored_read(slurp(r->dir + "/run/restored.txt"), &restored)) page.restored = std::move(restored);
        const std::string base = whole ? std::string() : slurp(r->dir + "/base.vcd", kMostWaves);
        const std::string_view kept = base;
        const bool woke = whole || page.restored;
        if (raw.empty()) r->problem = status ? "it did not build, or did not run: its tab has its output" : "it wrote no waves ($dumpvars says which)";
        else if (woke) (void)vcd_join(whole ? nullptr : &kept, raw, whole ? 0 : page.restored->fs, &r->waves, &r->problem);
        std::string why;
        const std::string pack = checkpoint_pack(r->sources);
        bool ok = true;
        if (whole && !(raw.empty() && status)) {
            ok = put(r->dir + "/design.txt", pack, &why) && put(r->dir + "/config.txt", r->run.config, &why) && put(r->dir + "/times.txt", r->times + "\n", &why) && put(r->dir + "/base.vcd", r->waves, &why);
            if (r->check) {
                const VcdCompared c = vcd_compare(slurp(r->dir + "/checked.vcd", kMostWaves), r->waves, *r->check);
                const std::string at = checkpoint_time_text(*r->check);
                if (!c.ok) page.check = c.why;
                else if (!c.first) page.check = "the restarted run was the same from " + at + " to the end, " + checkpoint_time_text(c.end) + ", in all " + std::to_string(c.signals) + " signals";
                else
                    page.check = "the restarted run differs from " + checkpoint_time_text(c.first->fs) + " on: " + c.first->path + " was " + c.first->was + " there, and is " + c.first->is +
                                 (c.first->others ? " (and " + std::to_string(c.first->others) + " more signals)" : std::string()) + ". The change shows before the checkpoint at " + at + ": restart from an earlier one";
                gone(r->dir + "/checked.vcd");
            }
        }
        if (woke) ok = ok && put(r->dir + "/shown.txt", pack, &why) && put(r->dir + "/page.md", checkpoint_markdown(page), &why);
        if (!ok) r->problem = "could not write " + r->dir + ": " + why;
        return [this, r, status] { read(r, status); };
    });
}

// What came of it, shown.
void CheckpointFeature::read(const ReadyPtr& r, int status) {
    --ui_->working;
    const CheckpointPage& page = r->page;
    const std::string waves = r->dir + "/waves.vcd", &name = r->config.name;
    if (!r->waves.empty()) {
        for (WaveView* v : hdl_tools_.wave_views(false))
            if (WaveTabs::path(*v) == waves) WaveTabs::compare(*v, *v);  // (what is on show now: the run before)
        std::string why;
        if (!fs_write(waves, r->waves, &why)) return status_.notify("Could not write " + waves + ": " + why, 1);
        r->waves.clear();
        panels_.show_waves(waves, false, true);
        hdl_tools_.sim_again_by([this] {
            if (busy()) ui_->again = true;
            else before_cursor(true);
        }, waves);
    }
    const auto open = [this, title = "Checkpoints: " + name, page = checkpoint_markdown(r->page)] { panels_.open_page(title, page); };
    const std::string end = status ? " (it ended with status " + std::to_string(status) + ")" : std::string();
    if (!r->problem.empty()) status_.notify(name + ": " + r->problem + end, 1);
    else if (page.restored) {
        const CheckpointRestored& x = *page.restored;
        std::string text = name + " run from its checkpoint at " + checkpoint_time_text(x.fs);
        for (size_t i = 0; i < x.added.size() && i < 3; ++i) text += (i ? ", " : "; new state: ") + x.added[i].path;
        if (x.added.size() > 3) text += " and " + std::to_string(x.added.size() - 3) + " more";
        status_.notify_act(text + end, 0, "Show", open);
    } else if (!r->from.empty()) {
        status_.notify(name + " ended before its checkpoint" + end + ": its tab has its output", 1);
    } else if (!page.check.empty()) {
        status_.notify_act(name + ": " + page.check, 0, "Show", open);
    } else if (!r->design.cuts.empty() && r->saved.empty()) {
        status_.notify(name + " ended before its first checkpoint (" + r->times + "): say an earlier time" + end, 1);
    } else if (!r->design.cuts.empty()) {
        status_.notify_act(name + ": " + std::to_string(r->saved.size()) + (r->saved.size() == 1 ? " checkpoint, at " : " checkpoints, to ") + checkpoint_time_text(r->saved.back().fs) + end, 0, "Show", open);
    }
    if (std::exchange(ui_->again, false)) before_cursor(true);
}

}  // namespace blit

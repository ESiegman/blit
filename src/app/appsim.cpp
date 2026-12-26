// Simulation runs and their waves (native-fpga.md 7). A task whose run is
// a simulation (its kind "simulation", or a command that runs Verilator,
// Icarus or SymbiYosys: simrun.hpp) has, as it ends, the dump it wrote
// found on a worker (here, or on the project's machine by its find: the
// run's output and command read first, then the folder it ran in), and the
// wave tab opens it beside the run's terminal, or reads it again if it is
// open. "Open the last run's waves" (gW in Normal mode) opens that dump
// again, or with no run yet the newest dump in the project. The line
// coverage a Verilator run wrote (its coverage.dat, read through
// verilator_coverage --write-info, or an lcov .info written as it ran) is
// shown in the sources' gutters as a test run's with coverage is.
#include <SDL3/SDL.h>
#include <memory>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "appsim.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "shell.hpp"
#include "fsio.hpp"
#include "hdlgen.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "simrun.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"
#include "tests.hpp"
#include "threadstart.hpp"
#include "wake.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

// (The wave tab's event: wave_sync takes what was found.)
void wake() {
    post_wake(Wake::kWave);
}

i64 wall_now() { return static_cast<i64>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

// A dump looked for: after a run in `dir` (what its output said and its
// command named; when it started), or the project's newest.
struct Seek {
    std::string dir;
    std::vector<std::string> said, named, sources;
    i64 started = -1;  // (this machine's clock, seconds; -1: any time: the newest in the project)
    bool chord = false;
    std::string text;  // (all the run said, for its timing violations)
};
struct Found {
    std::string path;  // (whole: "" none)
    bool chord = false;
    std::string dir;
    std::vector<std::pair<std::string, FileCoverage>> coverage;  // (the lines the run's coverage says ran, by file)
    std::string cov_from;  // (where that was read from, from the folder)
    std::string text;      // (Seek's)
};

// A coverage file a run may write: Verilator's coverage.dat (or one named
// for coverage), or an lcov tracefile made from one.
bool is_coverage(std::string_view name) {
    const bool named = name.find("cov") != std::string_view::npos;
    return (name.ends_with(".dat") && named) || (name.ends_with(".info") && named);
}

// The coverage a run wrote, read (a worker's call): its newest coverage
// file, a .dat made an lcov tracefile by verilator_coverage there.
std::vector<std::pair<std::string, FileCoverage>> coverage_of(const Seek& l, std::string* from, std::stop_token stop) {
    const i64 ago = std::max<i64>(0, wall_now() - l.started);
    std::string host, there;
    const bool remote = split_remote(l.dir, &host, &there);
    std::vector<SimDump> found;
    if (remote) {
        std::string out;
        if (fs_run(l.dir, files_written_command(ago, {"*cov*.dat", "*cov*.info"}), &out, 20'000, stop)) found = sim_find_read(out, ago);
    } else {
        found = files_written_here(l.dir, l.started - 2, is_coverage);
    }
    if (found.empty()) return {};
    const std::string& f = found.front().path;
    std::string text;
    if (f.ends_with(".dat")) {
        if (!fs_run(l.dir, "verilator_coverage --write-info /dev/stdout " + sh_quote(f), &text, 30'000, stop) || text.find("SF:") == std::string::npos) return {};
    } else if (std::string why; !fs_read_whole(l.dir + "/" + f, &text, &why, 64u << 20, stop)) {
        return {};
    }
    std::vector<std::pair<std::string, FileCoverage>> out = parse_lcov(text, remote ? there : l.dir);
    if (remote) {  // (its whole paths are that machine's)
        const std::string prefix = l.dir.substr(0, l.dir.size() - there.size());
        for (auto& [path, c] : out)
            if (path.starts_with('/')) path = prefix + path;
    }
    *from = f;
    return out;
}

// What a look comes to: the dump's whole path, or "" (a worker's call:
// files read, here or there).
std::string look_for(const Seek& l, std::stop_token stop) {
    // (How long ago the run started, as of now: the look may come well after
    // the run ended, on a busy machine.)
    const i64 ago = l.started < 0 ? -1 : std::max<i64>(0, wall_now() - l.started);
    std::string host, there;
    const bool remote = split_remote(l.dir, &host, &there);
    const std::string prefix = remote ? l.dir.substr(0, l.dir.size() - there.size()) : std::string();
    std::vector<SimDump> found;
    if (remote) {
        std::string out;
        if (!fs_run(l.dir, sim_find_command(ago), &out, 20'000, stop)) return {};
        found = sim_find_read(out, ago);
    } else {
        found = sim_find_here(l.dir, l.started >= 0 ? l.started - 2 : 0);
    }
    std::vector<std::string> named = l.named;
    for (const std::string& s : l.sources) {
        std::string text, why;
        if (fs_read_whole(s.starts_with('/') ? prefix + s : l.dir + "/" + s, &text, &why, 4u << 20, stop))
            for (std::string& n : sim_dumpfiles(text)) named.push_back(std::move(n));
    }
    // (Those named by a path out of the folder, or into a hidden one of it: files too, if they were written during the run.)
    std::vector<std::string> names = l.said;
    names.insert(names.end(), named.begin(), named.end());
    std::vector<SimDump> outside;
    if (!names.empty() && remote) {
        std::string out;
        if (fs_run(l.dir, sim_named_command(names), &out, 20'000, stop)) outside = sim_find_read(out, ago);
    } else if (!names.empty()) {
        outside = sim_named_here(l.dir, l.started >= 0 ? l.started - 2 : 0, names, found);
    }
    const std::string chosen = sim_choose(found, l.said, named, outside);
    if (chosen.empty()) return {};
    return chosen.starts_with('/') ? prefix + chosen : full_path(l.dir + "/" + chosen);
}

}  // namespace

struct SimFeature::SimUi {
    std::mutex mu;
    std::condition_variable_any cv;
    std::deque<Seek> seeks;    // (mu)
    std::vector<Found> found;  // (mu)
    bool busy = false;         // (mu) a look being made
    std::string last;          // the dump the last run wrote (its whole path)
    // "Rerun the simulation on each save": the last run's folder and command,
    // run again as an HDL source is saved, its waves kept first to compare.
    bool on_save = false;
    std::string last_dir, last_cmd;
    std::string last_folder;  // (the folder open then: a save in another project's is not of this run)
    std::function<void()> again;  // (the last run was a feature's own: this runs it again)
    u32 reruns = 0;
    std::vector<std::pair<u64, Seek>> ended;  // runs ended, by their terminals, their output still to be read
    std::jthread worker;       // (last: it stops first)

    SimUi() {
        worker = jthread_start([this](std::stop_token st) {
            for (;;) {
                Seek l;
                {
                    std::unique_lock lock(mu);
                    cv.wait(lock, st, [&] { return !seeks.empty(); });
                    if (st.stop_requested()) return;
                    l = std::move(seeks.front());
                    seeks.pop_front();
                    busy = true;
                }
                Found f{look_for(l, st), l.chord, l.dir, {}, {}, l.text};
                if (!l.chord) f.coverage = coverage_of(l, &f.cov_from, st);
                {
                    std::lock_guard lock(mu);
                    found.push_back(std::move(f));
                    busy = false;
                }
                wake();
            }
        });
    }
    ~SimUi() {
        worker.request_stop();
        cv.notify_all();
    }
    void ask(Seek l) {
        {
            std::lock_guard lock(mu);
            seeks.push_back(std::move(l));
        }
        cv.notify_all();
    }
};

// The project's folder open now ("" with none).
std::string SimFeature::folder_now() const { return workspace_.open_folder() ? workspace_.build_root() : std::string(); }

// A run of a task has ended (build_ended): a simulation's dump looked for,
// once what its terminal says can be read (sim_sync: its terminal is
// being looked at now).
void SimFeature::ended(u64 term, const std::string& dir, const std::string& cmd, i64 started, std::function<void()> again) {
    if (!simui_) simui_ = std::make_shared<SimUi>();
    Seek l;
    l.dir = dir;
    sim_named(cmd, &l.named, &l.sources);
    l.started = started;
    simui_->last_dir = dir, simui_->last_cmd = again ? std::string() : cmd, simui_->again = std::move(again);
    simui_->last_folder = folder_now();
    simui_->ended.emplace_back(term, std::move(l));
    wake();
}

// A run of a feature's own (one with checkpoints) is the last one now.
void SimFeature::again_by(std::function<void()> again, const std::string& waves) {
    if (!simui_) simui_ = std::make_shared<SimUi>();
    simui_->again = std::move(again);
    simui_->last_folder = folder_now();
    simui_->last = waves;
}

// What the worker found: a run's dump opened, or read again; the chord's
// (with no run yet) opened, or said to be none.
void SimFeature::sync() {
    if (!simui_) return;
    for (auto& [term, l] : std::exchange(simui_->ended, {})) {
        TermLines lines;
        if (const Doc* d = docs_.find_doc(term); d && d->term) panels_.term_lines(*d, &lines);
        l.said = sim_dumps_said(lines.text);
        l.text = std::move(lines.text);
        simui_->ask(std::move(l));
    }
    std::vector<Found> found;
    {
        std::lock_guard lock(simui_->mu);
        found.swap(simui_->found);
    }
    for (Found& f : found) {
        if (!f.coverage.empty()) {  // (the run's coverage: in the sources' gutters)
            const std::string root = workspace_.build_root();
            const size_t n = tests_.test_take_coverage(std::move(f.coverage), root.empty() ? f.dir : root);
            status_.notify("Coverage of " + std::to_string(n) + (n == 1 ? " file" : " files") + " from " + f.cov_from, 0);
        }
        if (f.path.empty()) {
            if (f.chord) status_.notify("No waves (.vcd or .fst) in " + f.dir);
            continue;
        }
        if (!f.chord) simui_->last = f.path;
        panels_.show_waves(f.path, f.chord, !f.chord);
        if (!f.chord) hdl_tools_.wave_timing_log(f.path, f.text);
    }
}

// "Open the last run's waves": the dump the last simulation run wrote, or
// the newest in the project.
void SimFeature::last_waves() {
    if (!simui_) simui_ = std::make_shared<SimUi>();
    if (!simui_->last.empty()) {
        panels_.show_waves(simui_->last, true, false);
        return;
    }
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open a folder first");
    Seek l;
    l.dir = root;
    l.chord = true;
    simui_->ask(std::move(l));
}

// "Rerun the simulation on each save (on or off)".
void SimFeature::on_save_toggle() {
    if (!simui_) simui_ = std::make_shared<SimUi>();
    SimUi& u = *simui_;
    if (u.on_save) {
        u.on_save = false;
        return status_.notify("No longer rerunning the simulation on each save");
    }
    if (u.last_cmd.empty() && !u.again) return status_.notify("Run a simulation first (\"Run this testbench\", or a task that simulates): that run is the one done again on each save", 1);
    u.on_save = true;
    status_.notify("Rerunning the simulation on each save of an HDL source, its waves compared with the run before");
}

// A file saved: an HDL source, with rerunning on: the last run's waves
// kept to compare with (their tab's "keep this run"), and the run again.
void SimFeature::saved(const std::string& path) {
    if (!simui_ || !simui_->on_save || (simui_->last_cmd.empty() && !simui_->again)) return;
    if (!(path.ends_with(".sv") || path.ends_with(".v") || path.ends_with(".svh") || path.ends_with(".vh") || vhdl_source_name(path) || hdl_frontend_of(path))) return;  // (or one that Verilog is made from)
    SimUi& u = *simui_;
    // (Another project's source, its folder opened since the run: nothing of this run's.)
    if (folder_now() != u.last_folder) {
        const std::string file = full_path(path);
        if (!path_within(file, u.last_folder.empty() ? u.last_dir : u.last_folder)) return;
    }
    for (WaveView* v : hdl_tools_.wave_views(false))
        if (WaveTabs::path(*v) == u.last) WaveTabs::compare(*v, *v);  // (what is on show now: the run before)
    ++u.reruns;
    if (u.again) return u.again();
    BuildTask t;
    t.name = "Simulation (rerun on save)";
    t.cmd = u.last_cmd;
    t.kind = "simulation";
    build_.run_task(u.last_dir, u.last_cmd, t);
}

bool SimFeature::busy() const {
    if (!simui_) return false;
    if (!simui_->ended.empty()) return true;
    std::lock_guard lock(simui_->mu);
    return simui_->busy || !simui_->seeks.empty() || !simui_->found.empty();
}

}  // namespace blit

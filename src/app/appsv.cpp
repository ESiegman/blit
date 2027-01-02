// SystemVerilog verification in the app. What it shows is a tab of text of
// its own (as the system log's is: read-only, coloured in runs, each line
// knowing what it is), with keys of its own:
//
//   - the simulation configurations (.blit/sim.json, svconfig.hpp): the
//     active one's file lists put together are the project's file list (the
//     language servers', the hierarchy's, the schematic's), and "Run the
//     simulation…" compiles and runs it once, with a test and a seed, in the
//     output terminal, its output kept as the run's log;
//   - regressions (svregress.hpp): a file's tests × seeds × configurations
//     run as jobs on N workers (here, or a farm's submit command), each
//     configuration compiled once first; the dashboard tab shows each job as
//     it ends and the failures grouped by their first error; a run is kept
//     in .blit/regress/ and two compared; a job, or every job that failed,
//     run again exactly;
//   - a simulation's log (svlog.hpp): its lines coloured by severity,
//     filtered by severity, UVM component and id, a file(line) gone to, a
//     time sent to the waves, two logs compared with their times and seeds
//     masked;
//   - the assertions a run's output says failed, and their failures drawn
//     over the waves; those of a regression's jobs, or of a folder of
//     results, as a grid of assertions against seeds (appsvmatrix.cpp);
//   - functional coverage (svcov.hpp): a report's covergroups, each
//     coverpoint's coverage after its line in the source, a cross as a
//     matrix;
//   - UVM's structure and randomization (svuvm.hpp): classes and what they
//     extend, the factory's overrides, config_db's sets matched to its gets,
//     the TLM connections as a diagram; a class's random variables and
//     constraints, a preview of samples made by the simulator, and why a
//     randomize() failed;
//   - register maps (svreg.hpp), as a table and as a UVM package or C header;
//   - an X at the waves' cursor traced back (svxtrace.hpp).
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <set>

#include "amount.hpp"
#include "appsv.hpp"
#include "appsvtab.hpp"
#include "appsim.hpp"
#include "builds.hpp"
#include "configpick.hpp"
#include "doc.hpp"
#include "regspace.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "scripthooks.hpp"
#include "engine.hpp"
#include "filelist.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "lsp.hpp"
#include "grid.hpp"
#include "hdlindex.hpp"
#include "hexdiff.hpp"
#include "mainqueue.hpp"
#include "simprof.hpp"
#include "svconfig.hpp"
#include "svcov.hpp"
#include "svlog.hpp"
#include "svreg.hpp"
#include "svregress.hpp"
#include "svuvm.hpp"
#include "svtrigger.hpp"
#include "svxtrace.hpp"
#include "textbox.hpp"
#include "vim.hpp"
#include "wake.hpp"
#include "waveflow.hpp"
#include "wavetabs.hpp"
#include "wave.hpp"

namespace blit {

namespace {

// Now, as a run's name in its folder (20261207-093012) or as it is shown (2026-12-07 09:30:12).
std::string clock_text(bool for_files) {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    char b[64];
    if (for_files) std::strftime(b, sizeof b, "%Y%m%d-%H%M%S", &tm);
    else std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

FileListIo here_io() {
    FileListIo io;
    io.read = [](const std::string& p, std::string* t) { return fs_read(p, t); };
    io.exists = [](const std::string& p, bool dir) { return fs_kind(p) == (dir ? 2 : 1); };
    io.env = [](const std::string& n) {
        const char* v = SDL_getenv(n.c_str());
        return std::string(v ? v : "");
    };
    return io;
}

constexpr const char* kSimHere = "The simulations of .blit/sim.json run on this machine: a project on another machine has \"Run this testbench\"";

bool hdl_file(const std::string& p) { return p.ends_with(".sv") || p.ends_with(".svh") || p.ends_with(".v") || p.ends_with(".vh"); }

// A template for .blit/sim.json, from the file lists the folder has.
std::string config_template(const std::vector<std::string>& lists, const std::string& top) {
    SimConfigs c;
    for (const char* tool : {"verilator", "icarus"}) {
        SimConfig s;
        s.name = tool, s.tool = tool, s.top = top;
        s.filelists = lists;
        if (std::string_view(tool) == "verilator") s.options = {"--timing", "-Wno-fatal"};
        c.configs.push_back(std::move(s));
    }
    c.active = "verilator";
    return sim_configs_text(c);
}

}  // namespace

SvFeature::SvUi& SvFeature::ui() {
    if (!svui_) svui_ = std::make_shared<SvUi>();
    return *svui_;
}

// ---------------------------------------------------------------- tabs

Doc* SvFeature::show_tab(const std::string& title, u8 kind) { return show_tab(title, kind, &ui().tab_ids[kind]); }

Doc* SvFeature::show_tab(const std::string& title, u8 kind, u64* id) {
    Doc* d = panels_.view_open(id, title.c_str());
    d->title = title;
    d->no_numbers = true;
    if (!d->sv || d->sv->kind != kind) {
        d->sv = std::make_shared<SvTab>();
        d->sv->kind = kind;
    }
    return d;
}

void SvFeature::tab_fill(Doc& d, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line) {
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), line, 0);
    d.style_bits[kStError] = (kInkDiagnostic + 0) << kCellInkShift;
    d.style_bits[kStWarn] = (kInkDiagnostic + 1) << kCellInkShift;
    d.style_bits[kStOk] = kInkAdded << kCellInkShift;
}

void SvFeature::fill(Doc& d, SvOut& o, i64 line) {
    // A tab at its top (a new one): the cursor on its first line that leads somewhere.
    if (line < 0 && d.ed.buf.line_of(d.ed.cursor()) == 0) {
        for (size_t k = 0; k < o.acts.size(); ++k) {
            const SvAct& a = o.acts[k];
            if (!a.file.empty() || a.job >= 0 || !a.time.empty() || a.group >= 0) {
                line = static_cast<i64>(k);
                break;
            }
        }
    }
    d.sv->acts = std::move(o.acts);
    tab_fill(d, std::move(o.text), std::move(o.off), std::move(o.style), line);
}

// ---------------------------------------------------------------- configurations

// The configurations of a project (read again when the file changed).
const SimConfigs* SvFeature::configs(const std::string& root, std::string* why) {
    SvUi& u = ui();
    const std::string path = root + "/.blit/sim.json";
    const i64 st = file_stamp(path);
    if (is_remote(root)) {  // (they run here alone: what is there is not looked for)
        if (why) *why = kSimHere;
        return nullptr;
    }
    const u64 choice = chosen_changes();
    if (u.cfg_path != path || u.cfg_stamp != st || u.cfg_choice != choice) {
        NamedConfigs<SimConfigs> c = named_load(kSimConfigs, root);
        u.cfg_path = path, u.cfg_stamp = st, u.cfg_choice = choice;
        u.cfg_why = std::move(c.why), u.cfgs = std::move(c.all);
    }
    if (why) *why = u.cfg_why;
    return u.cfg_why.empty() ? &u.cfgs : nullptr;
}

namespace {

// A configuration's build folder.
std::string build_dir(const std::string& root, const std::string& name) { return root + "/.blit/sim/" + name; }

// The configuration's list written flat in its build folder (the simulator's -f, the servers' list).
std::string write_flat(const std::string& root, const SimConfig& c, const FileList& fl) {
    const std::string dir = build_dir(root, c.name);
    std::string err;
    (void)fs_mkdirs(dir, &err);  // (as below)
    const std::string flat = dir + "/files.f";
    const std::string text = sim_flat_list(fl, c.tool == "xsim");
    std::string had;
    if (!fs_read(flat, &had) || had != text) (void)fs_write(flat, text, &err);  // (not written: the simulator says it cannot open it)
    return flat;
}

}  // namespace

std::shared_ptr<const FileList> SvFeature::project_list(const std::string& root, std::string* list) {
    SvUi& u = ui();
    const SimConfigs* cs = configs(root, nullptr);
    const SimConfig* c = cs ? sim_config_find(*cs) : nullptr;
    if (!c || (c->filelists.empty() && c->files.empty())) return nullptr;
    const std::string key = root + "\n" + c->name + "\n" + std::to_string(u.cfg_stamp);
    bool fresh = u.fl && u.fl_key == key;
    for (const auto& [p, st] : u.fl_stamps) fresh = fresh && file_stamp(p) == st;
    if (!fresh) {
        auto fl = std::make_shared<FileList>(sim_config_list(*c, root, here_io()));
        u.fl_stamps.clear();
        for (const std::string& l : fl->lists) u.fl_stamps.push_back({l, file_stamp(l)});
        u.flat = write_flat(root, *c, *fl);
        u.fl = std::move(fl);
        u.fl_key = key;
    }
    if (list) *list = u.flat;
    return u.fl;
}

// The open folder, where its simulations run (said why not: "").
std::string SvFeature::sim_root() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1), std::string();
    if (is_remote(*root)) return status_.notify(kSimHere, 1), std::string();
    return *root;
}

ConfigWords SvFeature::config_words() {
    return {"The simulation configuration", "No .blit/sim.json yet: \"New simulation configuration\xE2\x80\xA6\" makes one", "New", [this] { config_new(); }, [this] { config_edit(); }};
}

// (The servers are given the list of the one in use.)
void SvFeature::config_used(const std::string& root, const std::string& name) {
    const SimConfigs* cs = configs(root, nullptr);
    const SimConfig* c = cs ? sim_config_find(*cs, name) : nullptr;
    if (c) status_.notify("Simulating with " + name + (c->tool.empty() ? std::string() : " (" + std::string(sim_tool_name(c->tool)) + ")") + ": its file lists are the project's now");
    code_.restart_servers();
}

void SvFeature::config_pick() {
    const std::string root = sim_root();
    if (root.empty()) return;
    const auto what = [](const SimConfig& c) {
        std::string s = c.tool.empty() ? "a command of its own" : std::string(sim_tool_name(c.tool)), lists;
        for (const std::string& f : c.filelists) lists += (lists.empty() ? "  " : ", ") + f;
        return s + lists;
    };
    config_choose(status_, config_words(), kSimConfigs, root, what, [this, root](const std::string& name) { config_used(root, name); });
}

// The file lists a folder has, for a configuration to start from.
std::vector<std::string> SvFeature::config_lists(const std::string& root) {
    std::vector<std::string> names;
    for (const FsEntry& e : fs_list(root))
        if (!e.dir) names.push_back(e.name);
    std::vector<std::string> lists = filelist_candidates(names, workspace_.config().hdl_filelist);
    if (lists.size() > 1) lists.resize(1);
    return lists;
}

void SvFeature::config_edit() {
    const std::string root = sim_root();
    if (!root.empty()) config_open(status_, docs_, config_words(), kSimConfigs.file, root, [this, root] { return config_template(config_lists(root), "tb"); });
}

// A new one: its simulator, its name, its top module. The sources are those
// of the one in use (the folder's own file list, where there is none).
void SvFeature::config_new() {
    const std::string root = sim_root();
    if (root.empty()) return;
    const NamedConfigs<SimConfigs> had = named_load(kSimConfigs, root);
    if (had.state == FileIs::kBroken) return config_missing(status_, config_words(), kSimConfigs.file, had.state, had.why);
    std::vector<std::string> tools = {"verilator", "icarus", "questa", "xcelium", "vcs", "xsim", "ghdl", "nvc"}, rows, notes;
    for (const std::string& t : tools) {
        rows.emplace_back(sim_tool_name(t));
        notes.emplace_back(Lsp::find_program(std::string(sim_tool_program(t))).empty() ? "not on the PATH" : "");
    }
    status_.choose("The simulator of the new configuration", std::move(rows), [this, root, tools, all = had.all](int i) {
        if (i < 0 || static_cast<size_t>(i) >= tools.size()) return;
        const std::string tool = tools[static_cast<size_t>(i)];
        status_.ask("The new configuration's name (its build goes in .blit/sim/NAME)", named_free(all, tool), [this, root, tool, all](const std::string& typed) -> std::string {
            const std::string name(str_trim(typed));
            if (name.empty() || name.find('/') != std::string::npos || name == "." || name == "..") return "It names a folder: no / in it, and not . or ..";
            if (sim_config_find(all, name)) return "There is one called " + name + " already";
            const SimConfig* const now = sim_config_find(all);
            status_.ask("Its top module (the testbench)", now && !now->top.empty() ? now->top : "tb", [this, root, tool, name](const std::string& top) -> std::string {
                config_add(root, tool, name, std::string(str_trim(top)));
                return {};
            });
            return {};
        });
    });
    status_.find_notes(std::move(notes));
}

void SvFeature::config_add(const std::string& root, const std::string& tool, const std::string& name, const std::string& top) {
    const std::vector<std::string> lists = config_lists(root);
    const bool done = config_change(status_, kSimConfigs, root, [&](SimConfigs& all) {
        const SimConfig* const from = sim_config_find(all);
        SimConfig c;
        c.name = name, c.tool = tool, c.top = top;
        if (from) c.filelists = from->filelists, c.files = from->files, c.defines = from->defines, c.incdirs = from->incdirs;
        else c.filelists = lists;
        if (tool == "verilator") c.options = {"--timing", "-Wno-fatal"};
        all.active = named_put(all, std::move(c));
    });
    if (!done) return;
    docs_.open_file(root + "/" + std::string(kSimConfigs.file.path));
    config_used(root, name);
}

// ---------------------------------------------------------------- a run

void SvFeature::run_ask() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    if (is_remote(*root)) return status_.notify(kSimHere, 1);
    std::string why;
    const SimConfigs* cs = configs(*root, &why);
    if (!cs || !sim_config_find(*cs)) return status_.notify((cs ? std::string("No configurations") : why) + ": \"Edit the simulation configurations\" makes one", 1);
    status_.ask("Run " + sim_config_find(*cs)->name + ": the test and the seed (both may be left out)", {}, [this](const std::string& typed) {
        std::string test, seed;
        const size_t sp = typed.find(' ');
        test = typed.substr(0, sp);
        if (sp != std::string::npos) seed = typed.substr(typed.find_first_not_of(' ', sp) == std::string::npos ? typed.size() : typed.find_first_not_of(' ', sp));
        run_once(test, seed);
    });
}

// The commands that compile a configuration, each tried when the one before
// it failed: with what counts how often its assertions are triggered
// (sim_count_options), then without. A simulator that cannot count them
// itself is given the sources with covers put in beside the assertions
// (svtrigger.hpp), which takes its preprocessor first (the engine given
// back); `then` is called here if there is nothing to wait for, and else on
// the main thread later. None: the configuration has a command of its own.
// `prepare`: what is still to come before the compile, run before the
// preprocessor too, as it may make what the sources include ("": nothing).
std::shared_ptr<Engine> SvFeature::compile_ways(const SimConfig& c, const FileList& fl, const std::string& root, const std::string& flat, const std::string& prepare,
                                                std::function<void(std::vector<std::string>)> then) {
    const std::string dir = build_dir(root, c.name);
    const std::string plain = sim_compile_command(c, fl, flat, dir);
    const std::vector<std::string> more = c.triggers ? sim_count_options(c.tool) : std::vector<std::string>();
    if (plain.empty() || more.empty()) {
        then(plain.empty() ? std::vector<std::string>() : std::vector<std::string>{plain});
        return nullptr;
    }
    SimConfig counted = c;
    counted.options.insert(counted.options.end(), more.begin(), more.end());
    const std::string pp = dir + "/preprocessed.sv", with = dir + "/counted.sv", list = dir + "/counted.f";
    const std::string first = sim_preprocess_command(c, flat, pp);
    if (first.empty()) {
        then({sim_compile_command(counted, fl, flat, dir), plain});
        return nullptr;
    }
    EngineSpec es;
    es.cwd = root;
    es.argv = {"/bin/sh", "-c", "mkdir -p " + shq(dir) + " && " + sim_prepared(prepare, first)};
    return Engine::run(std::move(es), {}, [this, counted, fl, dir, plain, pp, with, list, then](const EngineExit& x) {
        const bool made = x.started && x.code == 0;
        tasks_.main_queue().post([this, counted, fl, dir, plain, pp, with, list, then, made] {
            if (!made) return then({plain});  // (what is wrong is said by the compile)
            tasks_.job([counted, fl, dir, plain, pp, with, list, then](std::stop_token) -> std::function<void()> {
                std::string text, err;
                u32 covers = 0;
                bool ok = fs_read(pp, &text, 256u << 20);
                if (ok) text = sva_with_triggers(text, &covers);
                ok = ok && covers && fs_write(with, text, &err) && fs_write(list, sim_counted_list(fl, with), &err);
                std::vector<std::string> ways;
                if (ok) ways.push_back(sim_compile_command(counted, fl, list, dir));
                ways.push_back(plain);
                return [then, ways] { then(ways); };
            });
        });
    });
}

// A job run again by itself in the output terminal, with its test and its
// seed, as its regression ran it (and with its waves, where the run line
// writes them). `cell`: its place in the grid of assertions, whose column
// is what this run came to once it has ended (-1: none).
void SvFeature::job_again(const RegressJob& j, i64 cell) {
    const std::string* root = workspace_.open_folder();
    if (!root) return;
    SvUi& u = ui();
    std::string why;
    const SimConfigs* cs = configs(*root, &why);
    const SimConfig* found = cs ? sim_config_find(*cs, j.config) : nullptr;
    if (!found) return status_.notify(!cs ? why : j.config.empty() ? std::string("No simulation configuration") : "No configuration " + j.config, 1);
    const SimConfig conf = *found, *const c = &conf;  // (as it is shown where it is asked about)
    if (u.again_waits) return status_.notify("A run is being made ready");
    // (While the regression goes on, its build is the one to run: made again it would go from under the jobs.)
    bool built = false;
    if (u.reg && !u.reg->done && u.reg->root == *root)
        if (const auto it = u.reg->compile.find(c->name); it != u.reg->compile.end()) {
            if (it->second != 0) return status_.notify(c->name + (it->second < 0 ? " is being compiled for the regression: run it again after that" : u.reg->unprepared.contains(c->name) ? ": what comes before its compile failed" : " did not compile"), 1);
            built = true;
        }
    if (!build_.trusted_to_run(*root, c->name, sim_config_runs(*c))) return;
    const std::string dir = build_dir(*root, c->name);
    const FileList fl = sim_config_list(*c, *root, here_io());
    const std::string flat = write_flat(*root, *c, fl);
    SimRun run;
    run.test = j.test, run.seed = j.seed, run.plusargs = j.plusargs;
    run.job = dir + "/last", run.count = c->triggers;
    std::weak_ptr<SvUi::Checks> grid;
    if (cell >= 0) grid = u.checks;
    const std::string prepare = built ? std::string() : sim_prepare_command(*c, program_path());
    auto go = [this, r = *root, conf, prepare, flat, run, j2 = j, id = j.id, grid, cell](const std::vector<std::string>& ways) {
        SvUi& u2 = ui();
        u2.again_waits = false;
        u2.again = nullptr;
        std::string compile;
        for (const std::string& w : ways) compile += (compile.empty() ? "{ " : " || { ") + w + "; }";
        run_start(r, conf, sim_prepared(prepare, compile), flat, run, id, [this, j2] { job_again(j2); });
        u2.run_grid = grid, u2.run_cell = cell;
    };
    if (built) return go({});
    u.again_waits = true;
    std::shared_ptr<Engine> e = compile_ways(*c, fl, *root, flat, prepare, go);
    if (e && u.again_waits) u.again = std::move(e);
}

void SvFeature::run_once(const std::string& test, const std::string& seed) {
    const std::string* root = workspace_.open_folder();
    if (!root) return;
    SvUi& u = ui();
    std::string why;
    const SimConfigs* cs = configs(*root, &why);
    const SimConfig* found = cs ? sim_config_find(*cs) : nullptr;
    if (!found) return status_.notify(why.empty() ? std::string("No simulation configuration") : why, 1);
    const SimConfig conf = *found, *const c = &conf;  // (as it is shown where it is asked about)
    // (Its build is the regression's jobs' too: made again it would go from under them.)
    if (u.reg && !u.reg->done && u.reg->root == *root && u.reg->compile.contains(c->name))
        return status_.notify("A regression is running with " + c->name + "'s build: run the simulation once it has ended, or stop it first (\"Stop the regression\")", 1);
    if (!build_.trusted_to_run(*root, c->name, sim_config_runs(*c))) return;
    const FileList fl = sim_config_list(*c, *root, here_io());
    for (const FileListProblem& p : fl.problems)
        if (!p.warning) status_.notify(leaf(p.list) + ":" + std::to_string(p.line) + ": " + p.message, 1);
    const std::string flat = write_flat(*root, *c, fl);
    const std::string dir = build_dir(*root, c->name);
    SimRun run;
    run.test = test, run.seed = seed;
    const std::string name = c->name + (test.empty() ? std::string() : " " + test) + (seed.empty() ? std::string() : " seed " + seed);
    run_start(*root, *c, sim_prepared(sim_prepare_command(*c, program_path()), sim_compile_command(*c, fl, flat, dir)), flat, run, name, [this, test, seed] { run_once(test, seed); });
}

// One run in the output terminal, compiled first (`compile`, "": built
// already): what is kept of it for its end (its log, its waves), and how it
// is run once more (`again`).
void SvFeature::run_start(const std::string& root, const SimConfig& c, const std::string& compile, const std::string& flat, const SimRun& run, const std::string& name, std::function<void()> again) {
    SvUi& u = ui();
    const std::string dir = build_dir(root, c.name);
    u.run_log = sim_run_log(dir);
    u.waves_for(c, dir);
    u.run_job = run.job;
    u.run_grid.reset(), u.run_cell = -1;
    u.run_name = name;
    u.run_again = std::move(again);
    u.run_term = terms_.term_run(root, sim_logged_run(c, compile, flat, dir, run), "Simulation: " + name);
}

// "Profile the simulation (Verilator)": the active configuration built
// again in a folder of its own with --prof-cfuncs (gprof) and --prof-exec,
// run, and what gprof, verilator_profcfunc and verilator_gantt make of it
// shown on a page (simprof.hpp).
void SvFeature::profile() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    if (is_remote(*root)) return status_.notify(kSimHere, 1);
    std::string why;
    const SimConfigs* cs = configs(*root, &why);
    const SimConfig* found = cs ? sim_config_find(*cs) : nullptr;
    if (!found) return status_.notify(why.empty() ? std::string("No simulation configuration: \"Edit the simulation configurations\" makes one") : why, 1);
    if (found->tool != "verilator") return status_.notify("Profiling a simulation: a Verilator configuration (" + found->name + " is " + std::string(sim_tool_name(found->tool)) + "'s)", 1);
    if (!found->command.empty()) return status_.notify(found->name + " runs a command of its own: profiling needs blit's Verilator build", 1);
    SimConfig c = *found;
    if (!build_.trusted_to_run(*root, c.name, sim_config_runs(c))) return;
    const FileList fl = sim_config_list(c, *root, here_io());
    const std::string flat = write_flat(*root, c, fl);
    const std::string dir = build_dir(*root, c.name) + "-profile";
    c.options.push_back("--prof-cfuncs");
    c.options.push_back("--prof-exec");
    // (The execution profile of a thousand evaluations from the first: a
    // longer window's records cost enough to show in gprof's samples.)
    c.run_options.push_back("+verilator+prof+exec+file+" + dir + "/profile_exec.dat");
    c.run_options.push_back("+verilator+prof+exec+start+1");
    c.run_options.push_back("+verilator+prof+exec+window+1000");
    const std::string compile = sim_compile_command(c, fl, flat, dir);
    const std::string go = sim_run_command(c, flat, dir, SimRun{});
    const std::string bin = dir + "/obj_dir/V" + (c.top.empty() ? std::string("top") : c.top);
    const std::string d = shq(dir);
    // (gprof's samples written where blit reads them, whatever folder the run is in.)
    const std::string cmd = "rm -rf " + d + " && mkdir -p " + d + " && " + sim_prepared(sim_prepare_command(c, program_path()), compile) + " && { GMON_OUT_PREFIX=" + shq(dir + "/gmon") + "; export GMON_OUT_PREFIX; " + go +
                            "; }; s=$?; unset GMON_OUT_PREFIX; g=$(ls " + d + "/gmon.* 2>/dev/null | head -1); "
                            "if [ -n \"$g\" ]; then gprof -b " + shq(bin) + " \"$g\" > " + d + "/gprof.txt 2>/dev/null && verilator_profcfunc " + d + "/gprof.txt > " + d + "/profcfunc.txt; fi; "
                            "[ -f " + d + "/profile_exec.dat ] && verilator_gantt --no-vcd " + d + "/profile_exec.dat > " + d + "/gantt.txt 2>/dev/null; exit $s";
    const std::string name = c.name;
    std::vector<std::string> files = fl.files;
    tasks_.run_command(*root, cmd, "Profile: " + name, [this, dir, name, files, r = *root](int status) {
        SimProf p;
        std::string text;
        if (fs_read(dir + "/profcfunc.txt", &text, 16u << 20)) simprof_cfuncs(text, &p);
        text.clear();
        if (fs_read(dir + "/gantt.txt", &text, 16u << 20)) simprof_gantt(text, &p);
        if (p.by_module.empty() && p.code.empty() && p.summary.empty())
            return status_.notify(status ? "The profiled simulation failed: its tab has its output" : "The run left no profile (gprof and Verilator's verilator_profcfunc and verilator_gantt are needed)", 1);
        std::map<std::string, std::string> mods;
        for (const std::string& f : files) {
            std::string src;
            if (fs_read(f, &src, 8u << 20)) simprof_modules(src, f, &mods);
        }
        panels_.open_page("Profile: " + name, simprof_markdown(p, mods, r, name));
        if (status) status_.notify("The profiled simulation ended with status " + std::to_string(status) + ": the profile is of what it ran", 1);
    });
}

namespace {
constexpr u64 kMostLog = 64u << 20;  // of a run's log read as it ends
}

void SvFeature::run_ended(u64 doc, int status) {
    if (!svui_ || doc != svui_->run_term || !doc) return;
    SvUi& u = *svui_;
    u.run_term = 0;
    std::string text;
    if (!fs_read(u.run_log, &text, kMostLog)) return;
    u.asserts = checks_read(text).rows;
    u.asserts_from = u.run_name;
    if (const std::shared_ptr<SvUi::Checks> grid = u.run_grid.lock(); grid && grid == u.checks) matrix_again(static_cast<size_t>(u.run_cell), u.run_log, u.run_job, status);
    u.run_grid.reset();
    // (Questa's and xsim's waves, which blit's run line had them write: the
    // wave tab opens them, as a Verilator or Icarus task's are, if this run
    // wrote them.) And it is the simulation run last, done again as it was run.
    if (!u.run_waves.empty()) hdl_tools_.sim_ended(doc, u.run_dir, u.run_waves, u.run_started, u.run_again);
    else hdl_tools_.sim_again_by(u.run_again, {});
    waves_flag();
    u32 failed = 0;
    for (const AssertRow& r : u.asserts) failed += r.fails > 0;
    if (failed) {
        status_.notify(std::to_string(failed) + (failed == 1 ? " assertion" : " assertions") + " failed in " + u.run_name + ": \"Show the assertions\" lists them", 1);
    } else {
        const auto say = [this, name = u.run_name](const LogVerdict& v) {
            if (!v.passed) status_.notify(name + " failed: " + v.error, 1);
        };
        if (text.size() < kMostLog) say(regress_judge(text, status));
        else  // (the rest of it read on a worker)
            tasks_.job([say, log = u.run_log, status](std::stop_token stop) -> std::function<void()> {
                return [say, v = judge_log(log, status, [&] { return stop.stop_requested(); })] { say(v); };
            });
    }
    if (Doc* d = u.tab_ids[kSvAsserts] ? docs_.find_doc(u.tab_ids[kSvAsserts]) : nullptr; d && d->sv) asserts_show(text, u.run_name);
}

// ---------------------------------------------------------------- regressions

void SvFeature::regress_pick() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    if (is_remote(*root)) return status_.notify(kSimHere, 1);
    // The file in front, if it is one; else those in the project whose names say so.
    if (docs_.front_doc() && !docs_.front_doc()->ed.path.empty()) {
        const std::string p = full_path(docs_.front_doc()->ed.path);
        std::string head;
        if ((p.ends_with(".yaml") || p.ends_with(".yml") || p.ends_with(".json")) && fs_read(p, &head, 1u << 20) && head.find("tests") != std::string::npos) return regress_start(p);
    }
    std::vector<std::string> files;
    for (const std::string& f : files_under(*root, {".yaml", ".yml", ".json"}, 4, 4000)) {
        const std::string name = str_lower(leaf(f));
        if (name.find("regress") == std::string::npos && name.find("nightly") == std::string::npos && name.find("tests") == std::string::npos) continue;
        std::string head;
        if (fs_read(f, &head, 1u << 20) && head.find("tests") != std::string::npos) files.push_back(f);
    }
    if (files.empty()) return status_.notify("No regression file in the project (a .yaml or .json with tests in it, its name with \"regress\" in it)", 1);
    std::vector<std::string> items;
    for (const std::string& f : files) items.push_back(f.substr(root->size() + 1));
    status_.choose("Run the regression", items, [this, files](int i) {
        if (i >= 0 && static_cast<size_t>(i) < files.size()) regress_start(files[static_cast<size_t>(i)]);
    });
}

void SvFeature::regress_start(const std::string& file) {
    const std::string* root = workspace_.open_folder();
    if (!root) return;
    std::string text, why;
    if (!fs_read(file, &text, 4u << 20)) return status_.notify("Could not read " + file, 1);
    RegressSpec s;
    if (!regress_read(text, !file.ends_with(".json"), &s, &why)) return status_.notify(leaf(file) + ": " + why, 1);
    const SimConfigs* cs = configs(*root, &why);
    if (!cs) return status_.notify(why + ": a regression runs the simulation configurations (\"Edit the simulation configurations\")", 1);
    const SimConfig* active = sim_config_find(*cs);
    std::vector<RegressJob> jobs = regress_jobs(s, active ? active->name : std::string(), static_cast<u64>(std::time(nullptr)));
    regress_launch(std::move(jobs), s.name.empty() ? leaf(file) : s.name, file, s.workers, s.timeout, s.submit);
}

void SvFeature::regress_launch(std::vector<RegressJob> jobs, const std::string& name, const std::string& file, u32 workers, u32 timeout, const std::string& submit) {
    const std::string* root = workspace_.open_folder();
    if (!root) return;
    SvUi& u = ui();
    if (u.reg && !u.reg->done) return status_.notify("A regression is running: \"Stop the regression\" first", 1);
    std::string why;
    const SimConfigs* cs = configs(*root, &why);
    if (!cs) return status_.notify(why, 1);
    auto r = std::make_shared<SvUi::Regress>();
    r->cfgs = *cs;
    for (const RegressJob& j : jobs)
        if (!sim_config_find(r->cfgs, j.config)) return status_.notify("No simulation configuration " + (j.config.empty() ? std::string("is active") : "\"" + j.config + "\"") + " (in .blit/sim.json), which " + j.id + " runs in", 1);
    r->root = *root;
    r->submit = !submit.empty() ? submit : r->cfgs.submit;
    std::set<std::string> used;
    for (const RegressJob& j : jobs) used.insert(j.config);
    std::string runs;
    for (const std::string& c : used) runs += (runs.empty() ? "" : "\n") + sim_config_runs(*sim_config_find(r->cfgs, c), c == *used.rbegin() ? r->submit : std::string());
    if (!build_.trusted_to_run(r->root, "Regression " + name, runs)) return;
    // (Two runs in one second, a short regression's: the second's name has
    // _2 after it, and so on, which sorts after the first's, so that each is kept.)
    const std::string stamp = clock_text(true);
    r->dir = *root + "/.blit/regress/" + stamp;
    for (int n = 2; fs_kind(r->dir) != 0 || fs_kind(r->dir + ".json") != 0; ++n) r->dir = *root + "/.blit/regress/" + stamp + "_" + std::to_string(n);
    r->json = r->dir + ".json";
    std::string err;
    if (!fs_mkdirs(r->dir, &err)) return status_.notify("Could not make " + r->dir + ": " + err, 1);
    r->run.name = name, r->run.file = file, r->run.started = clock_text(false);
    regress_own_ids(&jobs);  // (those of a run kept by an older blit may share one)
    r->run.jobs = std::move(jobs);
    for (RegressJob& j : r->run.jobs) j.state = JobState::kWaiting, j.log = r->dir + "/" + j.id + ".log", j.error.clear(), j.cause.clear(), j.seconds = 0, j.status = 0;
    r->workers = std::max<u32>(1, workers ? workers : std::max(1u, std::min(8u, SDL_GetNumLogicalCPUCores() > 1 ? static_cast<u32>(SDL_GetNumLogicalCPUCores()) / 2 : 1u)));
    r->timeout = timeout;
    r->started_ns = SDL_GetTicksNS();
    u.reg = r;
    FeedRun feed;
    feed.kind = "sim", feed.maker = "regression", feed.name = "Regression " + name, feed.cmd = runs;
    feed.ask = "{\"v\":1,\"name\":" + json::quoted(name) + ",\"file\":" + json::quoted(file) + ",\"run\":" + json::quoted(r->json) + ",\"workers\":" + std::to_string(r->workers) + ",\"timeout\":" + std::to_string(timeout) + ",\"submit\":" + json::quoted(submit) + "}";
    r->kept = finished_runs().begin(r->root, std::move(feed));
    running_jobs().begin({.name = "Regression " + name, .kind = "regression", .key = "regression", .progress = [w = std::weak_ptr(r)] {
        const auto run = w.lock();
        if (!run) return std::string();
        const auto over = std::ranges::count_if(run->run.jobs, [](const RegressJob& j) { return j.state != JobState::kWaiting && j.state != JobState::kRunning; });
        return std::to_string(over) + "/" + std::to_string(run->run.jobs.size());
    }, .live = [w = std::weak_ptr(r)] {
        const auto run = w.lock();
        return run && !run->done;
    }, .stop = [this] { regress_stop(); }});
    u.checks_last = false;
    // Each configuration's list written, and compiled once, before the jobs.
    for (const std::string& name2 : used) {
        const SimConfig& c = *sim_config_find(r->cfgs, name2);
        r->flats[c.name] = write_flat(*root, c, sim_config_list(c, *root, here_io()));
        r->compile[c.name] = -1;
        if (sim_prepare_command(c, program_path()).empty()) regress_compile(c.name);
        else r->to_prepare.push_back(c.name);
    }
    regress_prepare();
    status_.notify("Regression " + name + ": " + std::to_string(r->run.jobs.size()) + (r->run.jobs.size() == 1 ? " job" : " jobs") + " on " + std::to_string(r->workers) +
           (r->workers == 1 ? " worker" : " workers") + (r->submit.empty() ? std::string() : ", submitted with " + r->submit.substr(0, r->submit.find(' '))));
    Doc* d = show_tab("Regression: " + name, kSvRegress);
    u.regress_doc = d->id;
    d->sv->live = true;
    d->sv->kept.clear();
    regress_next();
}

// What comes before the configurations' compiles (sim.json's "prepare" and
// "images"), one after another: two of them may build the same firmware. One
// that another has too runs once. Each configuration is compiled as its own is done.
void SvFeature::regress_prepare() {
    const std::shared_ptr<SvUi::Regress> r = ui().reg;
    while (r && !r->stopped && !r->to_prepare.empty()) {
        const std::string cname = r->to_prepare.front();
        r->to_prepare.erase(r->to_prepare.begin());
        const std::string cmd = sim_prepare_command(*sim_config_find(r->cfgs, cname), program_path());
        const std::string dir = build_dir(r->root, cname), log = dir + "/compile.log";
        if (const auto it = r->prepared.find(cmd); it != r->prepared.end()) {
            if (it->second.empty()) {
                regress_compile(cname);
            } else {
                r->compile[cname] = 1, r->compile_error[cname] = it->second;
                r->unprepared.insert(cname);
                std::string err;
                (void)fs_write(log, it->second + "\n", &err);  // (what its jobs' log is: the whole of it is the first one's)
            }
            continue;
        }
        EngineSpec es;
        es.cwd = r->root;
        es.argv = {"/bin/sh", "-c", "mkdir -p " + shq(dir) + " && { " + cmd + "; } > " + shq(log) + " 2>&1"};
        r->compilers.push_back(Engine::run(std::move(es), {}, [this, weak = std::weak_ptr(r), cname, cmd, log](const EngineExit& x) {
            // (its log read here, on the engine's own thread)
            const int code = x.started ? x.code : -1;
            LogVerdict v;
            if (code != 0) v = judge_log(log, code < 0 ? 127 : code, [&] { return weak.expired(); });
            tasks_.main_queue().post([this, weak, cname, cmd, v = std::move(v), code, err = x.error] {
                const std::shared_ptr<SvUi::Regress> rr = weak.lock();
                if (!rr || rr->stopped) return;
                rr->prepared[cmd] = code == 0 ? std::string() : !err.empty() ? err : v.error.empty() ? "it ended with status " + std::to_string(code) : v.error;
                if (code == 0) {
                    regress_compile(cname);
                } else {
                    rr->compile[cname] = 1, rr->compile_error[cname] = rr->prepared[cmd];
                    rr->unprepared.insert(cname);
                }
                regress_prepare();
                regress_next();
            });
        }));
        return;
    }
}

// A configuration compiled, once, before the regression's jobs that run in it.
void SvFeature::regress_compile(const std::string& config) {
    const std::shared_ptr<SvUi::Regress> r = ui().reg;
    const SimConfig& c = *sim_config_find(r->cfgs, config);
    const FileList fl = sim_config_list(c, r->root, here_io());
    const std::string dir = build_dir(r->root, c.name);
    const std::weak_ptr<SvUi::Regress> weak = r;
    std::shared_ptr<Engine> first = compile_ways(c, fl, r->root, r->flats[c.name], {}, [this, weak, cname = c.name, dir](const std::vector<std::string>& ways) {
        const std::shared_ptr<SvUi::Regress> made = weak.lock();
        if (!made || made->stopped) return;
        if (ways.empty()) {
            made->compile[cname] = 0;
            return;
        }
        const std::string log = dir + "/compile.log";
        std::string compile;
        for (const std::string& w : ways) compile += (compile.empty() ? "{ " : " || { ") + w + "; } > " + shq(log) + " 2>&1";
        EngineSpec es;
        es.cwd = made->root;
        es.argv = {"/bin/sh", "-c", "mkdir -p " + shq(dir) + " && { " + compile + "; }"};
        made->compilers.push_back(Engine::run(std::move(es), {}, [this, weak, cname, log](const EngineExit& x) {
            // (its log read here, on the engine's own thread, all of it)
            const int code = x.started ? x.code : -1;
            LogVerdict v;
            if (code != 0) v = judge_log(log, code < 0 ? 127 : code, [&] { return weak.expired(); });
            tasks_.main_queue().post([this, weak, cname, v = std::move(v), code, err = x.error] {
                const std::shared_ptr<SvUi::Regress> rr = weak.lock();
                if (!rr || rr->stopped) return;
                if (code == 0) {
                    rr->compile[cname] = 0;
                } else {
                    rr->compile[cname] = 1;
                    rr->compile_error[cname] = !err.empty() ? err : v.error.empty() ? "the compile failed" : v.error;
                }
                regress_next();
            });
        }));
    });
    if (first) r->compilers.push_back(std::move(first));
}

// The jobs going on topped up to the workers, once their configurations are compiled; the end said.
void SvFeature::regress_next() {
    if (!svui_ || !svui_->reg) return;
    SvUi& u = *svui_;
    SvUi::Regress& r = *u.reg;
    if (r.done) return;
    const bool compiling = std::ranges::any_of(r.compile, [](const auto& kv) { return kv.second < 0; });
    while (!compiling && !r.stopped && r.engines.size() < r.workers && r.next < r.run.jobs.size()) {
        const size_t i = r.next++;
        RegressJob& j = r.run.jobs[i];
        if (r.compile[j.config] == 1) {
            j.state = JobState::kFailed;
            j.error = (r.unprepared.contains(j.config) ? "what comes before the compile failed: " : "the compile failed: ") + r.compile_error[j.config];
            j.cause = regress_cause(r.compile_error[j.config]);
            j.log = build_dir(r.root, j.config) + "/compile.log";
            continue;
        }
        // (No waves: the jobs run at once in the configuration's one folder,
        // and a regression's are not looked at. One run again by itself has them.)
        SimConfig c = *sim_config_find(r.cfgs, j.config);
        c.waves = false;
        SimRun run;
        run.test = j.test, run.seed = j.seed, run.plusargs = j.plusargs;
        run.job = job_folder(j), run.count = c.triggers;
        const std::string cmd = "mkdir -p " + shq(run.job) + " && cd " + shq(r.root) + " && " + sim_run_command(c, r.flats[c.name], build_dir(r.root, c.name), run);
        EngineSpec es;
        es.cwd = r.root;
        es.timeout_ms = r.timeout * 1000;
        es.argv = {"/bin/sh", "-c", sim_submit(r.submit, cmd, j.id, j.log) + " > " + shq(j.log) + " 2>&1"};
        j.state = JobState::kRunning;
        r.began[i] = SDL_GetTicksNS();
        std::weak_ptr<SvUi::Regress> weak = u.reg;
        r.engines[i] = Engine::run(std::move(es), {}, [this, weak, i, log = j.log](const EngineExit& x) {
            // (its log read here, on the engine's own thread, all of it: a chatty test's error is at its end)
            LogVerdict judged;
            if (!x.cancelled) judged = judge_log(log, x.started ? x.code : 127, [&] { return weak.expired(); });
            tasks_.main_queue().post([this, weak, i, x, v = std::move(judged)] {
                const std::shared_ptr<SvUi::Regress> rr = weak.lock();
                if (!rr || i >= rr->run.jobs.size()) return;
                RegressJob& job = rr->run.jobs[i];
                job.seconds = static_cast<double>(SDL_GetTicksNS() - rr->began[i]) / 1e9;
                job.status = x.started ? x.code : -1;
                if (x.cancelled) {
                    job.state = JobState::kStopped;
                } else {
                    job.state = v.passed && !x.timed_out ? JobState::kPassed : JobState::kFailed;
                    job.error = x.timed_out ? "took longer than " + std::to_string(rr->timeout) + " s: stopped" : !x.started ? x.error : v.error;
                    job.error_line = v.line;
                    job.cause = job.state == JobState::kFailed ? regress_cause(job.error) : std::string();
                }
                // (the engine's own thread is what called this: let go of it later, not from under it)
                if (const auto it = rr->engines.find(i); it != rr->engines.end()) {
                    std::shared_ptr<Engine> e = std::move(it->second);
                    rr->engines.erase(it);
                    tasks_.main_queue().post([e] {});
                }
                regress_next();
            });
        });
    }
    const bool all = r.next >= r.run.jobs.size() && r.engines.empty() && !compiling;
    if ((all || (r.stopped && r.engines.empty())) && !r.done) {
        r.done = true;
        for (RegressJob& j : r.run.jobs)
            if (j.state == JobState::kWaiting || j.state == JobState::kRunning) j.state = JobState::kStopped;
        r.run.seconds = static_cast<double>(SDL_GetTicksNS() - r.started_ns) / 1e9;
        std::string err;
        (void)fs_write(r.json, regress_run_json(r.run), &err);  // (the run's record, for the regressions' history: its results are shown either way)
        u32 passed = 0, failed = 0;
        for (const RegressJob& j : r.run.jobs) passed += j.state == JobState::kPassed, failed += j.state == JobState::kFailed;
        if (const RunHandle kept = std::exchange(r.kept, nullptr)) {
            FeedRun& k = kept->run;
            k.stopped = r.stopped, k.status = r.stopped ? -1 : failed ? 1 : 0;
            k.summary = std::to_string(passed) + " passed, " + std::to_string(failed) + " failed" + (r.stopped ? ", stopped" : "");
            for (const RegressJob& j : r.run.jobs) k.log += std::string(job_state_name(j.state)) + "  " + j.id + "  " + time_text(j.seconds * 1e9) + (j.error.empty() ? std::string() : "  " + j.error) + "\n";
            kept->results.push_back({"regression.json", {}, regress_run_json(r.run), {}});
            finished_runs().end(kept);
        }
        status_.notify("Regression " + r.run.name + (r.stopped ? " stopped" : " done") + ": " + std::to_string(passed) + " passed, " + std::to_string(failed) + " failed (" + time_text(r.run.seconds * 1e9) + ")",
               failed ? 1 : 0);
        // (init.lua's: blit.on("User", { pattern = "RegressionDone" }, ...), what it came to as its data)
        scripts_.script_event("RegressionDone", r.run.file,
                           {ScriptField{"name", r.run.name, 0, 's'}, ScriptField{"file", r.json, 0, 's'}, ScriptField{"passed", {}, static_cast<double>(passed), 'n'},
                            ScriptField{"failed", {}, static_cast<double>(failed), 'n'}, ScriptField{"stopped", {}, r.stopped ? 1.0 : 0.0, 'b'}, ScriptField{"seconds", {}, r.run.seconds, 'f'}});
    }
    regress_fill();
    matrix_sync();
}

void SvFeature::regress_stop() {
    if (!svui_ || !svui_->reg || svui_->reg->done) return status_.notify("No regression is running");
    SvUi::Regress& r = *svui_->reg;
    r.stopped = true;
    for (auto& [i, e] : r.engines)
        if (e) e->cancel();
    for (auto& e : r.compilers)
        if (e) e->cancel();
    for (auto& [c, st] : r.compile)
        if (st < 0) st = 1, r.compile_error[c] = "stopped";
    regress_next();
}

void SvFeature::regress_fill() {
    if (!svui_) return;
    for (const u64 id : {svui_->regress_doc, svui_->kept_doc})
        if (Doc* d = id ? docs_.find_doc(id) : nullptr; d && d->sv) regress_fill(*d);
}

// The dashboard: the run's counts, its failures grouped by their first error, then each job.
void SvFeature::regress_fill(Doc& doc) {
    SvUi& u = ui();
    SvTab& t = *doc.sv;
    if (t.live && u.reg) t.run = u.reg->run;
    const RegressRun& run = t.run;
    SvOut o;
    u32 passed = 0, failed = 0, running = 0, waiting = 0, stopped = 0;
    for (const RegressJob& j : run.jobs) {
        passed += j.state == JobState::kPassed, failed += j.state == JobState::kFailed, running += j.state == JobState::kRunning;
        waiting += j.state == JobState::kWaiting, stopped += j.state == JobState::kStopped;
    }
    const bool live = t.live && u.reg && !u.reg->done;
    const double took = live ? static_cast<double>(SDL_GetTicksNS() - u.reg->started_ns) / 1e9 : run.seconds;
    o.put("Regression " + run.name, kStAccent);
    o.put("  \xC2\xB7 " + leaf(run.file) + "  \xC2\xB7 " + run.started + "  \xC2\xB7 " + time_text(took * 1e9), kStMuted);
    o.end();
    o.put(std::to_string(run.jobs.size()) + " jobs: ");
    o.put(std::to_string(passed) + " passed", passed ? kStOk : kStMuted);
    o.put(", ");
    o.put(std::to_string(failed) + " failed", failed ? kStError : kStMuted);
    if (running) o.put(", " + std::to_string(running) + " running", kStAccent);
    if (waiting) o.put(", " + std::to_string(waiting) + " waiting", kStMuted);
    if (stopped) o.put(", " + std::to_string(stopped) + " stopped", kStWarn);
    if (live && u.reg) {
        const bool compiling = std::ranges::any_of(u.reg->compile, [](const auto& kv) { return kv.second < 0; });
        if (compiling) o.put("  \xC2\xB7 compiling", kStAccent);
    }
    o.end();
    o.put("Enter its log \xC2\xB7 r run it again \xC2\xB7 R the failed ones again \xC2\xB7 f failures only \xC2\xB7 a assertions by seed \xC2\xB7 v coverage \xC2\xB7 c compare with a kept run" + std::string(live ? " \xC2\xB7 s stop" : ""), kStMuted);
    o.end();
    const auto clusters = regress_clusters(run.jobs);
    if (!clusters.empty()) {
        o.end();
        o.put("Failures by first error (" + std::to_string(clusters.size()) + ")", kStAccent);
        o.end();
        for (const auto& [cause, idx] : clusters) {
            SvAct a;
            a.job = static_cast<i64>(idx[0]);
            o.put(pad("  " + std::to_string(idx.size()), 6), kStError);
            o.put(cause.size() > 140 ? cause.substr(0, 139) + "\xE2\x80\xA6" : cause);
            std::string who;
            for (size_t k = 0; k < idx.size() && k < 4; ++k) who += (k ? ", " : "") + run.jobs[idx[k]].id;
            if (idx.size() > 4) who += " and " + std::to_string(idx.size() - 4) + " more";
            o.put("   " + who, kStMuted);
            o.end(a);
        }
    }
    o.end();
    o.put("Jobs", kStAccent);
    o.end();
    size_t w = 8;
    for (const RegressJob& j : run.jobs) w = std::max(w, std::min<size_t>(48, j.id.size()));
    for (size_t i = 0; i < run.jobs.size(); ++i) {
        const RegressJob& j = run.jobs[i];
        if (t.failed_only && j.state != JobState::kFailed) continue;
        SvAct a;
        a.job = static_cast<i64>(i);
        const u8 st = j.state == JobState::kPassed ? kStOk : j.state == JobState::kFailed ? kStError : j.state == JobState::kRunning ? kStAccent : kStMuted;
        o.put(pad("  " + std::string(job_state_name(j.state)), 11), st);
        o.put(pad(j.id, w + 2));
        o.put(pad(j.state == JobState::kWaiting ? std::string() : j.state == JobState::kRunning ? "" : time_text(j.seconds * 1e9), 12), kStMuted);
        if (!j.error.empty()) o.put(j.error.size() > 160 ? j.error.substr(0, 159) + "\xE2\x80\xA6" : j.error, j.state == JobState::kFailed ? kStPlain : kStMuted);
        o.end(a);
    }
    fill(doc, o);
}

void SvFeature::regress_runs() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    std::vector<std::string> runs;
    for (const FsEntry& e : fs_list(*root + "/.blit/regress"))
        if (!e.dir && e.name.ends_with(".json")) runs.push_back(*root + "/.blit/regress/" + e.name);
    if (runs.empty()) return status_.notify("No regression has been run in this project yet", 1);
    std::ranges::reverse(runs);
    std::vector<std::string> items, read;
    for (const std::string& p : runs) {
        std::string text;
        RegressRun r;
        if (!fs_read(p, &text, 16u << 20) || !regress_run_read(text, &r)) continue;
        read.push_back(p);
        u32 passed = 0, failed = 0;
        for (const RegressJob& j : r.jobs) passed += j.state == JobState::kPassed, failed += j.state == JobState::kFailed;
        items.push_back(r.started + "  " + r.name + "  \xC2\xB7 " + std::to_string(passed) + " passed, " + std::to_string(failed) + " failed");
    }
    if (read.empty()) return status_.notify("None of the kept runs in " + *root + "/.blit/regress could be read", 1);
    status_.choose("A kept regression run", items, [this, runs = std::move(read)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < runs.size()) regress_kept(runs[static_cast<size_t>(i)]);
    });
}

void SvFeature::regress_kept(const std::string& path) {
    std::string text;
    RegressRun r;
    if (!fs_read(path, &text, 16u << 20) || !regress_run_read(text, &r)) return status_.notify("Could not read " + path, 1);
    // (In a tab of its own: the one of a regression going on goes on.)
    Doc* d = show_tab("Regression: " + r.name + " (" + r.started + ")", kSvRegress, &ui().kept_doc);
    d->sv->live = false;
    d->sv->kept = path;
    d->sv->run = std::move(r);
    regress_fill(*d);
}

// Again from Recent runs: the same jobs, with their seeds, as the
// configurations there are now run them.
void SvFeature::runs_listed() {
    finished_runs().maker("regression", {.again = [this](const FeedRun& r) {
                                             json::Doc doc;
                                             if (!doc.parse(r.ask) || doc.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was run was kept by another blit: run it from its file", 1);
                                             const json::Value ask = doc.root();
                                             const std::string from(ask["run"].str());
                                             std::string text;
                                             RegressRun was;
                                             if (!fs_read(from, &text, 16u << 20) || !regress_run_read(text, &was)) return status_.notify("The jobs of " + r.name + " were in " + from + ", which cannot be read now: run it from its file", 1);
                                             regress_launch(std::move(was.jobs), std::string(ask["name"].str()), std::string(ask["file"].str()), static_cast<u32>(ask["workers"].integer()), static_cast<u32>(ask["timeout"].integer()), std::string(ask["submit"].str()));
                                         },
                                         .open = [this](const FeedRun&, const RunFile& f) { regress_kept(f.path); }});
}

void SvFeature::regress_compare_with(u64 doc, const std::string& kept) {
    const Doc* now_doc = docs_.find_doc(doc);
    if (!now_doc || !now_doc->sv) return;
    const RegressRun now = now_doc->sv->run;
    std::string text;
    RegressRun was;
    if (!fs_read(kept, &text, 16u << 20) || !regress_run_read(text, &was)) return status_.notify("Could not read " + kept, 1);
    const RegressDiff df = regress_compare(was, now);
    Doc* d = show_tab("Regressions compared", kSvCompare);
    d->sv->run = now;
    SvOut o;
    o.put(now.name + " " + now.started, kStAccent);
    o.put(" against ", kStMuted);
    o.put(was.name + " " + was.started, kStAccent);
    o.end();
    std::map<std::string, size_t> at;
    for (size_t i = 0; i < now.jobs.size(); ++i) at[now.jobs[i].id] = i;
    auto part = [&](const char* title, const std::vector<std::string>& ids, u8 st) {
        o.end();
        o.put(std::string(title) + " (" + std::to_string(ids.size()) + ")", st);
        o.end();
        for (const std::string& id : ids) {
            SvAct a;
            const auto it = at.find(id);
            if (it != at.end()) a.job = static_cast<i64>(it->second);
            o.put("  " + id);
            if (it != at.end() && !now.jobs[it->second].error.empty()) o.put("   " + now.jobs[it->second].error, kStMuted);
            o.end(a);
        }
    };
    part("Failing now, passed then", df.broke, kStError);
    if (!df.first.empty()) part("Failing now, not finished then", df.first, kStError);
    part("Passing now, failed then", df.fixed, kStOk);
    part("Failing in both", df.still, kStWarn);
    if (!df.added.empty()) part("Only in this run", df.added, kStMuted);
    if (!df.gone.empty()) part("Only in the kept run", df.gone, kStMuted);
    fill(*d, o, 0);
}

// ---------------------------------------------------------------- a simulation's log

void SvFeature::log_pick() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    std::vector<std::pair<i64, std::string>> logs;
    for (const std::string& f : files_under(*root, {".log"}, 6, 4000)) logs.push_back({file_stamp(f), f});
    for (const std::string& f : files_under(*root + "/.blit", {".log"}, 4, 4000)) logs.push_back({file_stamp(f), f});
    std::ranges::sort(logs, std::greater<>());
    logs.erase(std::unique(logs.begin(), logs.end()), logs.end());
    if (logs.empty()) return status_.notify("No .log files in the project", 1);
    std::vector<std::string> items, paths;
    for (const auto& [st, f] : logs) items.push_back(f.substr(root->size() + 1)), paths.push_back(f);
    status_.choose("Open the simulation log", items, [this, paths](int i) {
        if (i >= 0 && static_cast<size_t>(i) < paths.size()) log_open(paths[static_cast<size_t>(i)]);
    });
}

void SvFeature::log_open(const std::string& path, const std::string& title, u32 at) {
    constexpr u64 kMost = 256u << 20;
    std::string text;
    if (!fs_read(path, &text, kMost + 1)) return status_.notify("Could not read " + path, 1);
    const bool cut = text.size() > kMost;
    if (cut) text.resize(text.rfind('\n', kMost) == std::string::npos ? kMost : text.rfind('\n', kMost));
    Doc* d = show_tab(title.empty() ? "Log: " + leaf(path) : title, kSvLog);
    SvTab& t = *d->sv;
    t.path = path;
    t.lines.clear();
    t.parsed.clear();
    size_t pos = 0;
    while (pos < text.size() && t.lines.size() < kSvLogLines) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string l = text.substr(pos, nl - pos);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        pos = nl + 1;
        t.parsed.push_back(log_line(l));
        t.lines.push_back(std::move(l));
    }
    t.cut = cut || pos < text.size();
    log_fill(*d, at);
}

namespace {

// A file a log names, here: whole, from the log's folder, from the project's, or a source of the same name the project's list has.
std::string source_of(const std::string& name, const std::string& near, const std::string& root, const FileList* fl) {
    if (name.empty()) return {};
    if (name[0] == '/') return fs_kind(name) == 1 ? name : std::string();
    for (const std::string& base : {near, root})
        if (!base.empty() && fs_kind(base + "/" + name) == 1) return base + "/" + name;
    if (fl) {
        const std::string tail = "/" + leaf(name);
        for (const std::string& f : fl->files)
            if (f.ends_with(tail)) return f;
    }
    if (!root.empty())
        for (const std::string& f : files_under(root, {leaf(name)}, 6, 4000))  // (those whose names only end so among them)
            if (leaf(f) == leaf(name)) return f;
    return {};
}

}  // namespace

void SvFeature::log_fill(Doc& d, u32 at) {
    SvTab& t = *d.sv;
    SvOut o;
    u32 counts[5] = {};
    for (const LogLine& l : t.parsed) ++counts[static_cast<u8>(l.sev)];
    o.put(leaf(t.path), kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(counts[4]) + " fatal, " + std::to_string(counts[3]) + " errors, " + std::to_string(counts[2]) + " warnings", kStMuted);
    const char* least = t.least == LogSev::kNone ? "all lines" : t.least == LogSev::kInfo ? "UVM's reports and worse" : t.least == LogSev::kWarning ? "warnings and worse" : "errors";
    o.put(std::string("  \xC2\xB7 showing ") + least + (t.component.empty() ? "" : ", of " + t.component) + (t.id.empty() ? "" : ", [" + t.id + "]"), kStMuted);
    o.end();
    if (t.cut) {
        o.put("Only its first " + std::to_string(t.lines.size()) + " lines are read: the log is longer, and what comes after them is not counted here", kStWarn);
        o.end();
    }
    o.put("Enter the source \xC2\xB7 t its time in the waves \xC2\xB7 v severity \xC2\xB7 c component \xC2\xB7 i id \xC2\xB7 F all \xC2\xB7 d compare with another log \xC2\xB7 a assertions \xC2\xB7 x randomize() failures", kStMuted);
    o.end();
    i64 cursor = -1;  // (the tab's line of the log's line `at`, where it is shown)
    u32 shown = t.cut ? 3 : 2;
    for (size_t i = 0; i < t.lines.size(); ++i) {
        const LogLine& l = t.parsed[i];
        if (t.least != LogSev::kNone && static_cast<u8>(l.sev) < static_cast<u8>(t.least)) continue;
        if (t.least == LogSev::kInfo && !l.uvm && l.sev == LogSev::kInfo) continue;
        if (!t.component.empty() && l.component != t.component) continue;
        if (!t.id.empty() && l.id != t.id) continue;
        SvAct a;
        a.file = l.file, a.line = l.line, a.time = l.time;
        if (at && i + 1 == at) cursor = shown;
        ++shown;
        const u8 st = l.sev == LogSev::kFatal || l.sev == LogSev::kError ? kStError : l.sev == LogSev::kWarning ? kStWarn : l.uvm ? kStPlain : kStMuted;
        if (l.uvm && !l.id.empty()) {  // (UVM's id in the accent)
            const std::string& s = t.lines[i];
            const size_t k = s.find("[" + l.id + "]");
            if (k != std::string::npos) {
                o.put(s.substr(0, k), st);
                o.put(s.substr(k, l.id.size() + 2), kStAccent);
                o.put(s.substr(k + l.id.size() + 2), st == kStPlain ? kStPlain : st);
                o.end(a);
                continue;
            }
        }
        o.put(t.lines[i].empty() ? std::string(" ") : t.lines[i], st);
        o.end(a);
    }
    fill(d, o, cursor);
}

void SvFeature::log_diff(const std::string& a, const std::string& b) {
    std::string ta, tb;
    if (!fs_read(a, &ta, 64u << 20) || !fs_read(b, &tb, 64u << 20)) return status_.notify("Could not read the logs", 1);
    const std::string na = leaf(a), nb = leaf(b) == na ? leaf(folder(b)) + "/" + leaf(b) : leaf(b);
    views_.text_compare(na + " \xE2\x87\x84 " + nb + " (masked)", a, na, log_masked(ta), b, nb, log_masked(tb));
}

// ---------------------------------------------------------------- assertions

void SvFeature::asserts_here() {
    SvUi& u = ui();
    // The log in front, else the last run's.
    if (docs_.front_doc() && docs_.front_doc()->sv && docs_.front_doc()->sv->kind == kSvLog) {
        std::string text;
        for (const std::string& l : docs_.front_doc()->sv->lines) text += l + "\n";
        return asserts_show(text, leaf(docs_.front_doc()->sv->path));
    }
    if (docs_.front_doc() && docs_.front_doc()->term) {  // (a terminal's output: what it shows)
        const std::string text = docs_.front_doc()->ed.buf.text(0, docs_.front_doc()->ed.buf.size());
        if (!text.empty()) return asserts_show(text, docs_.front_doc()->title);
    }
    std::string text;
    if (!u.run_log.empty() && fs_read(u.run_log, &text, 64u << 20)) return asserts_show(text, u.run_name);
    if (!u.asserts.empty()) return asserts_show({}, u.asserts_from);
    status_.notify("No run to read the assertions of: \"Run the simulation…\", or a simulation's log in front", 1);
}

void SvFeature::asserts_show(const std::string& output, const std::string& from) {
    SvUi& u = ui();
    if (!output.empty()) u.asserts = checks_read(output).rows, u.asserts_from = from;
    Doc* d = show_tab("Assertions", kSvAsserts);
    SvOut o;
    u32 failed = 0;
    for (const AssertRow& r : u.asserts) failed += r.fails > 0;
    o.put("Assertions in " + u.asserts_from, kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(u.asserts.size()) + " named, " + std::to_string(failed) + " failed", kStMuted);
    o.end();
    o.put("Enter its source \xC2\xB7 t its first failure in the waves", kStMuted);
    o.end();
    size_t w = 8;
    for (const AssertRow& r : u.asserts) w = std::max(w, std::min<size_t>(40, (r.path.empty() ? r.name : r.path).size()));
    if (u.asserts.empty()) o.put("No assertion's failure or count in the output", kStMuted), o.end();
    const std::string* root = workspace_.open_folder();
    std::string list_path;
    const std::shared_ptr<const FileList> fl = root ? hdl_tools_.hdl_project_list(&list_path) : nullptr;
    for (const AssertRow& r : u.asserts) {
        SvAct a;
        a.file = source_of(r.file, root ? *root : std::string(), root ? *root : std::string(), fl.get());
        a.line = r.line;
        if (!r.times.empty()) a.time = r.times[0];
        o.put(pad("  " + (r.path.empty() ? r.name : r.path), w + 4), r.fails ? kStError : kStOk);
        o.put(pad(std::to_string(r.fails) + " failed" + (r.passes ? ", " + std::to_string(r.passes) + " passed" : ""), 22), r.fails ? kStError : kStMuted);
        o.put(pad(r.times.empty() ? std::string() : "first at " + r.times[0], 20), kStMuted);
        o.put(pad(r.file.empty() ? std::string() : leaf(r.file) + ":" + std::to_string(r.line), 18), kStMuted);
        o.put(r.message);
        o.end(a);
    }
    fill(*d, o);
    waves_flag();
}

// The assertions' failures over the wave tabs open.
void SvFeature::waves_flag() {
    if (!svui_ || hdl_tools_.wave_views(false).empty()) return;
    std::vector<std::pair<std::string, std::string>> flags;
    for (const AssertRow& r : svui_->asserts)
        for (const std::string& tm : r.times) flags.push_back({tm, r.name});
    for (WaveView* v : hdl_tools_.wave_views(false)) WaveTabs::set_flags(*v, flags);
    status_.redraw();
}

// ---------------------------------------------------------------- functional coverage (its reading and its tab: appsvcov.cpp)

void SvFeature::cov_cross(size_t gi, size_t pi) {
    SvUi& u = ui();
    if (gi >= u.cov.groups.size() || pi >= u.cov.groups[gi].points.size()) return;
    const CovPoint& p = u.cov.groups[gi].points[pi];
    const CovMatrix m = cov_matrix(p);
    if (m.cols.size() <= 1 && !p.cross) return status_.notify(p.name + " is a coverpoint, not a cross", 1);
    Doc* d = show_tab("Cross: " + p.name, kSvCross);
    d->sv->group = gi, d->sv->point = pi;
    SvOut o;
    o.put("Cross " + p.name + " of " + u.cov.groups[gi].name, kStAccent);
    o.put("  \xC2\xB7 " + cov_note(p), kStMuted);
    o.end();
    o.put("each cell its hits: 0 never hit, \xC2\xB7 no such bin (ignored, or not crossed)", kStMuted);
    o.end();
    o.end();
    size_t rw = 4, cw = 3;
    for (const std::string& r : m.rows) rw = std::max(rw, std::min<size_t>(24, r.size()));
    for (const std::string& c : m.cols) cw = std::max(cw, std::min<size_t>(16, c.size()));
    for (const auto& row : m.hits)
        for (const i64 h : row) cw = std::max(cw, std::to_string(h).size());
    o.put(pad("", rw + 2));
    for (const std::string& c : m.cols) o.put(pad(c.substr(0, cw), cw + 2), kStAccent);
    o.end();
    // (a cell's colour by its share of the most hit: the heat)
    i64 most = 1;
    for (const auto& row : m.hits)
        for (const i64 h : row) most = std::max(most, h);
    for (size_t r = 0; r < m.rows.size(); ++r) {
        o.put(pad(m.rows[r].substr(0, rw), rw + 2), kStAccent);
        for (size_t c = 0; c < m.cols.size(); ++c) {
            const i64 h = m.hits[r][c];
            const std::string cell = h < 0 ? "\xC2\xB7" : std::to_string(h);
            o.put(pad(cell, cw + 2 + (h < 0 ? 1 : 0)), h < 0 ? kStMuted : h == 0 ? kStError : h * 4 < most ? kStWarn : kStOk);
        }
        o.end();
    }
    fill(*d, o, 0);
}

// A coverpoint's coverage after its line, in the sources on show.
void SvFeature::cov_marks(FrameDesc& fd, Font& font) {
    matrix_marks(fd, font);
    if (!svui_ || svui_->cov.groups.empty()) return;
    SvUi& u = *svui_;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || d->loading || d->wave || d->sch || d->sv || !hdl_file(d->ed.path)) continue;
        const std::string file = full_path(d->ed.path);
        SvUi::Notes& nt = u.notes[d->id];
        const u64 key[4] = {u.cov_gen, d->ed.revision(), font.generation(), std::hash<std::string>{}(file)};
        if (!std::equal(std::begin(key), std::end(key), std::begin(nt.key))) {
            nt.lines.clear();
            nt.texts.clear();
            std::copy(std::begin(key), std::end(key), std::begin(nt.key));
            for (const CovGroup& cg : u.cov.groups) {
                if (cg.repeats) continue;
                for (const CovPoint& p : cg.points) {
                    const HdlPlace at = cov_place(cg, p);
                    if (at.file != file || at.line == 0) continue;
                    const std::string said = cov_note(p);
                    TextBox box;
                    box.resize(std::min<u32>(static_cast<u32>(said.size()), 160), 1);
                    box.put(font, 0, 0, said, p.percent() >= 100 ? kInkAdded : p.covered() == 0 ? kInkDiagnostic : kInkMuted);
                    nt.lines.push_back({at.line - 1, std::move(box.cells)});
                    nt.texts.push_back(std::to_string(at.line) + ": " + said);
                }
            }
        }
        if (nt.lines.empty()) continue;
        std::vector<GridNote>& notes = u.view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        const size_t had = notes.size();
        for (const auto& [l, cells] : nt.lines) {
            if (l < g.top_line || l >= g.bottom() || l >= d->ed.buf.line_count()) continue;
            bool taken = false;
            for (size_t k = 0; k < had && !taken; ++k) taken = notes[k].after(l);
            if (taken) continue;
            const u64 start = d->ed.buf.line_start(l), end = d->ed.line_end(l);
            notes.push_back({l, d->ed.col_between(start, end) + 3, cells.data(), static_cast<u32>(cells.size())});
        }
        g.notes = notes;
    }
}

// ---------------------------------------------------------------- UVM

// The testbench's sources: the project's list's (with its .svh beside them), else every .sv and .svh in the project.
std::vector<SvFile> SvFeature::sources() {
    std::vector<SvFile> out;
    const std::string* root = workspace_.open_folder();
    std::vector<std::string> paths;
    if (const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list(); fl && !fl->files.empty()) {
        paths = fl->files;
        std::set<std::string> dirs;
        for (const std::string& f : fl->files) dirs.insert(folder(f));
        for (const std::string& d : fl->incdirs) dirs.insert(d);
        for (const std::string& d : dirs)
            for (const FsEntry& e : fs_list(d))
                if (!e.dir && (e.name.ends_with(".svh") || e.name.ends_with(".sv")) && std::ranges::find(paths, d + "/" + e.name) == paths.end()) paths.push_back(d + "/" + e.name);
    } else if (root && !is_remote(*root)) {
        paths = files_under(*root, {".sv", ".svh"}, 8, 4000);
    }
    for (const std::string& p : paths) {
        std::string text;
        if (hdl_tools_.hdl_text(p, &text)) out.push_back({p, std::move(text)});
    }
    return out;
}

void SvFeature::uvm_classes() {
    const std::vector<SvFile> files = sources();
    const std::vector<SvClass> classes = sv_classes(files);
    if (classes.empty()) return status_.notify("No classes in the sources (the project's file list, else its .sv and .svh files)", 1);
    Doc* d = show_tab("UVM classes", kSvClasses);
    SvOut o;
    o.put("Classes and what they extend", kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(classes.size()) + " in the sources; the UVM's own (and others' not in them) at the left, dimmed", kStMuted);
    o.end();
    for (const SvClassRow& r : sv_class_tree(classes)) {
        SvAct a;
        a.file = r.at.file, a.line = r.at.line;
        o.put(std::string(r.depth * 2 + 2, ' '));
        o.put(r.name, r.outside ? kStMuted : r.depth == 0 ? kStAccent : kStPlain);
        if (!r.outside) o.put("   " + leaf(r.at.file) + ":" + std::to_string(r.at.line), kStMuted);
        o.end(a);
    }
    fill(*d, o, 2);
}

void SvFeature::uvm_factory() {
    const std::vector<SvFile> files = sources();
    const std::vector<UvmCall> calls = uvm_calls(files);
    Doc* d = show_tab("UVM factory", kSvFactory);
    SvOut o;
    std::map<std::string, std::string> overridden;
    u32 n = 0;
    for (const UvmCall& c : calls) n += c.kind == UvmCall::kTypeOverride || c.kind == UvmCall::kInstOverride;
    o.put("The factory's overrides", kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(n) + ", in the order the sources make them; then what is made through the factory", kStMuted);
    o.end();
    o.end();
    for (const UvmCall& c : calls) {
        if (c.kind != UvmCall::kTypeOverride && c.kind != UvmCall::kInstOverride) continue;
        SvAct a;
        a.file = c.at.file, a.line = c.at.line;
        o.put(c.kind == UvmCall::kTypeOverride ? "  type      " : "  instance  ", kStMuted);
        o.put(c.a);
        o.put(" \xE2\x86\x92 ", kStMuted);
        o.put(c.b, kStAccent);
        if (c.kind == UvmCall::kInstOverride) o.put("  at " + c.path, kStWarn);
        o.put("   in " + c.in_class + ", " + leaf(c.at.file) + ":" + std::to_string(c.at.line), kStMuted);
        o.end(a);
        if (c.kind == UvmCall::kTypeOverride) overridden[c.a] = c.b;
    }
    if (!n) o.put("  none", kStMuted), o.end();
    o.end();
    o.put("Made through the factory", kStAccent);
    o.end();
    for (const UvmCall& c : calls) {
        if (c.kind != UvmCall::kCreate) continue;
        SvAct a;
        a.file = c.at.file, a.line = c.at.line;
        o.put("  " + pad(c.path.empty() ? std::string("?") : c.path, 16));
        o.put(c.a, kStPlain);
        if (const auto it = overridden.find(c.a); it != overridden.end()) o.put(" (made as " + it->second + ")", kStWarn);
        o.put("   in " + c.in_class + ", " + leaf(c.at.file) + ":" + std::to_string(c.at.line), kStMuted);
        o.end(a);
    }
    fill(*d, o, 2);
}

void SvFeature::uvm_config_db() {
    const std::vector<SvFile> files = sources();
    const std::vector<UvmCall> calls = uvm_calls(files);
    const std::vector<CdbMatch> matches = uvm_config_match(calls);
    // (the field at the cursor, if it is one a get or set names: only it)
    std::string only;
    if (docs_.front_doc() && !docs_.front_doc()->sv) {
        const Buffer& b = docs_.front_doc()->ed.buf;
        const u64 at = docs_.front_doc()->ed.cursor(), line = b.line_of(at), start = b.line_start(line);
        const std::string text = b.text(start, docs_.front_doc()->ed.line_end(line) - start);
        if (text.find("uvm_config_db") != std::string::npos)
            for (const UvmCall& c : calls)
                if ((c.kind == UvmCall::kGet || c.kind == UvmCall::kSet) && text.find(c.field) != std::string::npos && c.at.line == line + 1) only = c.field;
    }
    Doc* d = show_tab("uvm_config_db", kSvConfigDb);
    SvOut o;
    o.put("uvm_config_db: each get, and the sets that can reach it", kStAccent);
    o.put(only.empty() ? "  \xC2\xB7 by field, the set's path a glob against where the getter is made" : "  \xC2\xB7 " + only + " only", kStMuted);
    o.end();
    std::set<size_t> used;
    for (const CdbMatch& m : matches) {
        const UvmCall& g = calls[m.get];
        if (!only.empty() && g.field != only) continue;
        o.end();
        SvAct a;
        a.file = g.at.file, a.line = g.at.line;
        o.put("  get ", kStMuted);
        o.put(g.field, kStAccent);
        o.put(" #(" + g.type + ")", kStMuted);
        o.put("  in " + (g.in_class.empty() ? std::string("?") : g.in_class) + (g.path.empty() ? std::string() : " at \"" + g.path + "\"") + "   " + leaf(g.at.file) + ":" + std::to_string(g.at.line),
              kStMuted);
        o.end(a);
        if (m.sets.empty()) o.put("      no set reaches it", kStError), o.end(a);
        if (m.by_field_only) o.put("      (its class is made nowhere the sources say: matched by field alone)", kStMuted), o.end(a);
        for (const size_t s : m.sets) {
            used.insert(s);
            const UvmCall& c = calls[s];
            SvAct sa;
            sa.file = c.at.file, sa.line = c.at.line;
            o.put("      set by " + (c.in_class.empty() ? std::string("?") : c.in_class) + "  ", kStPlain);
            o.put("\"" + c.path + "\"", kStOk);
            o.put("  " + c.context + ", " + c.b + "   " + leaf(c.at.file) + ":" + std::to_string(c.at.line), kStMuted);
            o.end(sa);
        }
    }
    bool head = false;
    for (size_t s = 0; s < calls.size(); ++s) {
        const UvmCall& c = calls[s];
        if (c.kind != UvmCall::kSet || used.contains(s) || (!only.empty() && c.field != only)) continue;
        if (!head) o.end(), o.put("Sets no get reads", kStWarn), o.end(), head = true;
        SvAct a;
        a.file = c.at.file, a.line = c.at.line;
        o.put("  " + c.field + " at \"" + c.path + "\"  in " + c.in_class + "   " + leaf(c.at.file) + ":" + std::to_string(c.at.line), kStMuted);
        o.end(a);
    }
    if (matches.empty() && !head) o.put("  No uvm_config_db get or set in the sources", kStMuted), o.end();
    fill(*d, o, 0);
}

void SvFeature::uvm_tlm() {
    const std::vector<SvFile> files = sources();
    const std::vector<UvmCall> calls = uvm_calls(files);
    DiagramPage page;
    const std::string chart = uvm_tlm_mermaid(calls, &page.nodes);
    if (chart.empty()) return status_.notify("No TLM connections in the sources (a port's connect() in a connect_phase)", 1);
    page.title = page.heading = "TLM connections";
    page.diagrams.push_back({"", chart, {}, {}});
    page.details = "# TLM connections\n\n| Port | Connected to | In | Where |\n|---|---|---|---|\n";
    for (const UvmCall& c : calls)
        if (c.kind == UvmCall::kConnect) page.details += "| `" + c.a + "` | `" + c.b + "` | " + c.in_class + " | " + leaf(c.at.file) + ":" + std::to_string(c.at.line) + " |\n";
    panels_.open_diagram(std::move(page));
}

// ---------------------------------------------------------------- constraints

void SvFeature::rand_here() {
    if (!docs_.front_doc() || docs_.front_doc()->ed.path.empty()) return status_.notify("Not a SystemVerilog file", 1);
    const std::string file = full_path(docs_.front_doc()->ed.path);
    const u32 line = static_cast<u32>(docs_.front_cursor_line() + 1);
    std::vector<SvFile> files = sources();
    if (std::ranges::none_of(files, [&](const SvFile& f) { return f.path == file; })) files.push_back({file, docs_.front_doc()->ed.buf.text(0, docs_.front_doc()->ed.buf.size())});
    SvRandClass rc;
    if (!sv_rand_class(files, file, line, {}, &rc)) return status_.notify("The cursor is in no class", 1);
    Doc* d = show_tab("Constraints: " + rc.name, kSvRand);
    SvTab& t = *d->sv;
    // (Another class than the one shown: a preview being made is of that one.)
    if (t.rc.name != rc.name || t.path != file)
        if (SvUi& u = ui(); u.rand_engine && u.rand_engine->running()) u.rand_engine->cancel();
    t.rc = std::move(rc);
    t.samples.clear();
    t.conflicts.clear();
    t.sample_fails = 0;
    t.note.clear();
    t.bounds = sv_rand_bounds(t.rc);
    t.path = file;
    rand_refill(*d);
}

// The constraints tab drawn from what it holds: the class, blit's look at its bounds, the simulator's samples and what it said.
void SvFeature::rand_refill(Doc& dd) {
    Doc* d = &dd;
    SvTab& t = *d->sv;
    SvOut o;
    o.put("class " + t.rc.name, kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(t.rc.vars.size()) + " random variables, " + std::to_string(t.rc.constraints.size()) + " constraint blocks  \xC2\xB7 p preview samples by the simulator", kStMuted);
    o.end();
    o.end();
    o.put("Variables", kStAccent);
    o.end();
    for (const SvRandVar& v : t.rc.vars) {
        o.put("  " + pad(v.name, 16));
        o.put((v.randc ? "randc " : "rand ") + v.type + (v.scalar ? "" : "  (not previewed)"), kStMuted);
        o.end();
    }
    o.end();
    o.put("Constraints", kStAccent);
    o.end();
    for (const SvConstraint& c : t.rc.constraints) {
        SvAct a;
        a.file = c.at.file, a.line = c.at.line;
        o.put("  " + pad(c.name, 16), kStPlain);
        std::string body = c.body;
        for (char& ch : body)
            if (ch == '\n' || ch == '\t') ch = ' ';
        o.put(body.size() > 120 ? body.substr(0, 119) + "\xE2\x80\xA6" : body, kStMuted);
        std::string vs;
        for (const std::string& v : c.vars) vs += (vs.empty() ? "" : ", ") + v;
        if (!vs.empty()) o.put("   on " + vs, kStAccent);
        o.end(a);
    }
    if (!t.bounds.empty()) {
        o.end();
        o.put("These cannot all hold", kStError);
        o.end();
        for (const std::string& b : t.bounds) o.put("  " + b, kStError), o.end();
    }
    if (!t.note.empty()) {
        o.end();
        o.put(t.note, kStMuted);
        o.end();
    }
    if (!t.conflicts.empty()) {
        o.end();
        o.put("The simulator says these conflict", kStError);
        o.end();
        for (const SvConflict& c : t.conflicts) {
            SvAct a;
            a.file = c.file, a.line = c.line;
            o.put("  " + pad(c.name.empty() ? std::string("?") : c.name, 16), kStError);
            o.put(c.text, kStMuted);
            o.end(a);
        }
    }
    if (!t.samples.empty()) {
        o.end();
        o.put("Samples (" + std::to_string(t.samples.size()) + (t.sample_fails ? ", " + std::to_string(t.sample_fails) + " randomize() calls failed" : std::string()) + ")", kStAccent);
        o.end();
        std::vector<std::string> names;
        for (const SvRandVar& v : t.rc.vars)
            if (v.scalar) names.push_back(v.name);
        std::string head = "  ";
        for (const std::string& n : names) head += pad(n, std::max<size_t>(10, n.size() + 2));
        o.put(head, kStMuted);
        o.end();
        for (const auto& row : t.samples) {
            std::string l = "  ";
            for (size_t k = 0; k < names.size(); ++k) l += pad(k < row.size() ? row[k] : std::string(), std::max<size_t>(10, names[k].size() + 2));
            o.put(l);
            o.end();
        }
    }
    fill(*d, o);
}

// The class randomized by the simulator: a small test of its own, compiled
// with the active configuration's sources (Verilator or another one of the
// configurations' simulators), its samples read back.
void SvFeature::rand_preview(u64 doc) {
    Doc* d = docs_.find_doc(doc);
    if (!d || !d->sv || d->sv->kind != kSvRand) return;
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    SvUi& u = ui();
    if (u.rand_engine && u.rand_engine->running()) return status_.notify("A preview is being made");
    std::string why;
    const SimConfigs* cs = configs(*root, &why);
    SimConfig c;
    const SimConfig* const a = cs ? sim_config_find(*cs) : nullptr;
    if (a) c = *a;
    else c.name = "verilator", c.tool = "verilator";
    if (!c.command.empty() || c.tool == "icarus") {  // (Icarus has no constraint solver; a command of the project's own cannot be given the test)
        c.command.clear();
        c.tool = "verilator";
    }
    c.prepare.clear(), c.images.clear();  // (not run for it)
    if (a && !build_.trusted_to_run(*root, c.name, sim_config_runs(c))) return;
    d = docs_.find_doc(doc);
    if (!d || !d->sv) return;
    const SvTab& t = *d->sv;
    FileList fl = sim_config_list(c, *root, here_io());
    const bool listed = std::ranges::find(fl.files, t.path) != fl.files.end();
    const std::string dir = build_dir(*root, "rand-" + c.name);
    std::string err;
    const std::string test = dir + "/blit_rand_preview.sv";
    // (the class's own file in the list, or `included by the test; the test after the sources)
    if (!fs_mkdirs(dir, &err) || !fs_write(test, sv_rand_test(t.rc, 20, listed ? std::string() : t.path), &err)) return status_.notify("Cannot write " + test + ": " + err, 1);
    fl.files.push_back(test);
    if (!listed) fl.incdirs.push_back(folder(t.path));
    c.top = "blit_rand_preview";
    c.name = "rand-" + c.name;
    const std::string flat = write_flat(*root, c, fl);
    const std::string compile = sim_compile_command(c, fl, flat, dir);
    SimRun run;
    run.seed = "1";
    SimConfig quiet = c;  // (samples, not waves)
    quiet.waves = false;
    const std::string go = sim_run_command(quiet, flat, dir, run);
    EngineSpec es;
    es.cwd = *root;
    es.timeout_ms = 300'000;
    es.argv = {"/bin/sh", "-c", "{ " + compile + " && " + go + "; } 2>&1"};
    d->sv->note = "Making samples with " + std::string(sim_tool_name(c.tool)) + "\xE2\x80\xA6";
    auto out = std::make_shared<std::string>();
    auto mu = std::make_shared<std::mutex>();
    u.rand_pending = true;
    ++u.rand_made;
    u.rand_engine = Engine::run(
        std::move(es),
        [out, mu](std::string_view line, Engine::Stream) {
            std::lock_guard l(*mu);
            if (out->size() < (8u << 20)) out->append(line).push_back('\n');
        },
        [this, doc, out, mu, tool = c.tool, made = u.rand_made, cls = t.rc.name, file = t.path](const EngineExit& x) {
            std::string text;
            {
                std::lock_guard l(*mu);
                text = *out;
            }
            tasks_.main_queue().post([this, doc, text, x, tool, made, cls, file] {
                if (ui().rand_made == made) ui().rand_pending = false;
                Doc* dd = docs_.find_doc(doc);
                if (!dd || !dd->sv) return;
                SvTab& tt = *dd->sv;
                if (ui().rand_made != made || x.cancelled || tt.rc.name != cls || tt.path != file) return;  // (the tab has gone on to another class, or another preview)
                std::vector<std::string> names;
                for (const SvRandVar& v : tt.rc.vars)
                    if (v.scalar) names.push_back(v.name);
                tt.samples = sv_rand_samples(text, names, &tt.sample_fails);
                tt.conflicts = sv_rand_conflicts(text);
                if (!x.started) tt.note = "The preview could not run: " + x.error;
                else if (tt.samples.empty() && !tt.sample_fails) {
                    const LogVerdict v = regress_judge(text, x.code);
                    tt.note = std::string(sim_tool_name(tool)) + " made no samples" + (v.error.empty() ? std::string() : ": " + v.error);
                } else {
                    tt.note.clear();
                }
                rand_refill(*dd);
            });
        });
    rand_refill(*d);
}

void SvFeature::rand_explain(const std::string& output, const std::string& from) {
    if (output.empty()) return;
    const std::vector<SvConflict> cs = sv_rand_conflicts(output);
    Doc* d = show_tab("randomize() failures", kSvConflicts);
    SvOut o;
    o.put("randomize() failures in " + from, kStAccent);
    o.end();
    if (cs.empty()) o.put("  The output names no constraints in conflict", kStMuted), o.end();
    for (const SvConflict& c : cs) {
        SvAct a;
        a.file = c.file, a.line = c.line;
        const std::string* root = workspace_.open_folder();
        if (!a.file.empty() && root) a.file = source_of(a.file, *root, *root, hdl_tools_.hdl_project_list().get());
        o.put("  " + pad(c.name.empty() ? std::string("?") : c.name, 16), kStError);
        o.put(c.text, kStMuted);
        if (!c.file.empty()) o.put("   " + leaf(c.file) + ":" + std::to_string(c.line), kStMuted);
        o.end(a);
    }
    fill(*d, o, 0);
}

// ---------------------------------------------------------------- registers

void SvFeature::regs_pick() {
    if (docs_.front_doc() && !docs_.front_doc()->ed.path.empty()) {
        const std::string p = full_path(docs_.front_doc()->ed.path);
        if (p.ends_with(".rdl") || p.ends_with(".xml") || p.ends_with(".ipxact")) return regs_open(p);
    }
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    std::vector<std::string> files;
    for (const std::string& f : files_under(*root, {".rdl", ".xml", ".ipxact"}, 6, 4000)) {
        if (f.ends_with(".rdl")) {
            files.push_back(f);
            continue;
        }
        std::string text;
        if (fs_read(f, &text, 4096) && reg_file_is(f, text) && fs_read(f, &text, 32u << 20) && reg_file_has(f, text)) files.push_back(f);
    }
    if (files.empty()) return status_.notify("No register map in the project (a SystemRDL .rdl, or an IP-XACT .xml)", 1);
    std::vector<std::string> items;
    for (const std::string& f : files) items.push_back(f.substr(root->size() + 1));
    status_.choose("Open the register map", items, [this, files](int i) {
        if (i >= 0 && static_cast<size_t>(i) < files.size()) regs_open(files[static_cast<size_t>(i)]);
    });
}

void SvFeature::regs_open(const std::string& path) {
    std::string text, why;
    if (!hdl_tools_.hdl_text(path, &text) && !fs_read(path, &text, 64u << 20)) return status_.notify("Could not read " + path, 1);
    RegMap m;
    if (!reg_read(path, text, &m, &why)) return status_.notify(leaf(path) + ": " + why, 1);
    Doc* d = show_tab("Registers: " + (m.name.empty() ? leaf(path) : m.name), kSvRegs);
    d->sv->map = m;
    d->sv->path = path;
    SvOut o;
    u32 n = 0;
    for (const RegBlock& b : m.blocks) n += static_cast<u32>(b.regs.size());
    o.put("Register map " + m.name, kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(m.blocks.size()) + (m.blocks.size() == 1 ? " block, " : " blocks, ") + std::to_string(n) + " registers  \xC2\xB7 " + leaf(path), kStMuted);
    o.end();
    o.put("Enter its place in the file \xC2\xB7 s write a UVM register package \xC2\xB7 h write a C header", kStMuted);
    o.end();
    for (const RegBlock& b : m.blocks) {
        o.end();
        o.put(b.name, kStAccent);
        o.put("  at " + reg_hex(b.base, 32), kStMuted);
        o.end();
        for (const Reg& r : b.regs) {
            SvAct a;
            a.file = path, a.line = r.line;
            o.put("  " + reg_hex(b.base + r.offset, 32) + "  ", kStMuted);
            o.put(pad(r.name, 18));
            o.put(pad(r.access, 5), kStAccent);
            o.put("reset " + reg_hex(r.reset, r.width), kStMuted);
            if (!r.desc.empty()) o.put("   " + r.desc.substr(0, r.desc.find('\n')), kStMuted);
            o.end(a);
            for (const RegField& f : r.fields) {
                const std::string bits = f.width == 1 ? "[" + std::to_string(f.lsb) + "]" : "[" + std::to_string(f.lsb + f.width - 1) + ":" + std::to_string(f.lsb) + "]";
                o.put("              " + pad(bits, 8), kStMuted);
                o.put(pad(f.name, 16));
                o.put(pad(f.access, 5), kStAccent);
                o.put(f.has_reset ? "reset " + reg_hex(f.reset, f.width) : std::string("no reset"), kStMuted);
                if (!f.desc.empty()) o.put("   " + f.desc.substr(0, f.desc.find('\n')), kStMuted);
                o.end(a);
            }
        }
    }
    fill(*d, o);
}

void SvFeature::regs_write(bool header) {
    Doc* d = svui_ && svui_->tab_ids[kSvRegs] ? docs_.find_doc(svui_->tab_ids[kSvRegs]) : nullptr;
    if (!d || !d->sv || d->sv->map.blocks.empty()) return status_.notify("No register map open: \"Open a register map…\" first", 1);
    const RegMap& m = d->sv->map;
    std::string base = d->sv->path;
    base = base.substr(0, base.find_last_of('.'));
    const std::string name = m.name.empty() ? leaf(base) : reg_file_name(m.name);
    const std::string out = folder(d->sv->path) + "/" + (header ? name + "_regs.h" : name + "_ral_pkg.sv");
    std::string why;
    switch (writes_.write_files(header ? "the registers' C header" : "the registers' UVM package", {FileWrite::generated(out, header ? reg_c_header(m) : reg_sv_package(m))}, &why)) {
        case WriteAccess::kLeft: return;
        case WriteAccess::kFailed: return status_.notify("Could not write " + out + ": " + why, 1);
        case WriteAccess::kSame: status_.notify(leaf(out) + " is as the register map says already"); break;
        case WriteAccess::kWrote: status_.notify("Wrote " + leaf(out)); break;
    }
    docs_.open_file(out.c_str());
}

// ---------------------------------------------------------------- X traced back

void SvFeature::xtrace() {
    WaveView* v = hdl_tools_.wave_in_use(nullptr);
    if (!v) return status_.notify("No wave tab open", 1);
    const i64 chosen = WaveTabs::chosen_var(*v);
    if (chosen < 0) return status_.notify("Choose the signal that is X in the wave tab first", 1);
    const std::vector<std::string> paths = WaveTabs::var_paths(*v);
    if (static_cast<size_t>(chosen) >= paths.size()) return;
    if (hdl_tools_.hdl_wait_far([this] { xtrace(); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix) return status_.notify("No Verilog sources found (a file list, files.f, in the working folder)", 1);
    std::map<std::string, u32> by_path;
    for (size_t i = 0; i < paths.size(); ++i) by_path.emplace(paths[i], static_cast<u32>(i));
    auto value = [&](const std::string& p, std::string* bits) {
        auto it = by_path.find(p);
        if (it == by_path.end() && p.find('.') != std::string::npos) it = by_path.find("TOP." + p);
        if (it == by_path.end()) return false;
        return WaveTabs::bits_at_cursor(*v, it->second, bits);
    };
    auto read = [this](const std::string& f, std::string* t) { return hdl_tools_.hdl_text(f, t); };
    std::string start = paths[static_cast<size_t>(chosen)];
    if (start.starts_with("TOP.")) start.erase(0, 4);
    const std::vector<XStep> steps = x_trace(*ix, read, value, start);
    Doc* d = show_tab("Where the X comes from", kSvXTrace);
    SvOut o;
    o.put("From " + start, kStAccent);
    o.put("  \xC2\xB7 at the waves' cursor, each step the signal its driver reads that is X or Z too", kStMuted);
    o.end();
    o.end();
    for (size_t i = 0; i < steps.size(); ++i) {
        const XStep& s = steps[i];
        SvAct a;
        a.file = s.at.file, a.line = s.at.line;
        o.put(i + 1 == steps.size() && !s.why.empty() ? "\xE2\x96\xB6 " : "  ", kStError);
        o.put(pad(s.path, 32), i + 1 == steps.size() ? kStError : kStPlain);
        o.put(pad(s.value.size() > 18 ? s.value.substr(0, 17) + "\xE2\x80\xA6" : s.value, 20), s.value.find_first_of("xXzZ") != std::string::npos ? kStWarn : kStOk);
        if (!s.at.file.empty()) o.put(pad(leaf(s.at.file) + ":" + std::to_string(s.at.line), 16), kStMuted);
        o.put(s.line, kStMuted);
        o.end(a);
        if (!s.why.empty()) o.put("    " + s.why, i + 1 == steps.size() ? kStError : kStMuted), o.end(a);
    }
    fill(*d, o, static_cast<i64>(std::max<size_t>(2, o.acts.size()) - 1));
}

// ---------------------------------------------------------------- why a value

namespace {

// A path without the range its signal was declared with at its end: count[7:0]
// as count, mem[5][7:0] as mem[5], which is an element of its own.
std::string no_range(const std::string& path) {
    const size_t b = path.ends_with(']') ? path.rfind('[') : std::string::npos;
    return b != std::string::npos && path.find(':', b) != std::string::npos ? path.substr(0, b) : path;
}

// Bits as a number and the bits: "5 (101)", "200 ('hc8)", "xx01".
std::string why_shown(const std::string& bits) {
    if (bits.empty() || x_unknown(bits) || bits.size() > 64) return bits;
    u64 v = 0;
    for (const char c : bits) v = (v << 1) | (c == '1' ? 1 : 0);
    if (bits.size() == 1) return bits;
    char hex[24];
    std::snprintf(hex, sizeof hex, "'h%llx", static_cast<unsigned long long>(v));
    return std::to_string(v) + " (" + (bits.size() <= 8 ? bits : std::string(hex)) + ")";
}

}  // namespace

void SvFeature::why_failed(const std::string& path_in, i64 at) {
    WaveView* v = hdl_tools_.wave_in_use(nullptr);
    if (!v) return status_.notify("No wave tab open", 1);
    const std::vector<std::string> paths = WaveTabs::var_paths(*v);
    std::string path = path_in;
    if (path.empty()) {
        const i64 chosen = WaveTabs::chosen_var(*v);
        if (chosen < 0 || static_cast<size_t>(chosen) >= paths.size()) return status_.notify("Choose the signal in the wave tab first", 1);
        path = paths[static_cast<size_t>(chosen)];
    }
    if (hdl_tools_.hdl_wait_far([this, path, at] { why_failed(path, at); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix) return status_.notify("No Verilog sources found (a file list, files.f, in the working folder)", 1);
    std::map<std::string, u32> by_path;
    for (size_t i = 0; i < paths.size(); ++i) {
        by_path.emplace(paths[i], static_cast<u32>(i));
        if (const std::string whole = no_range(paths[i]); whole != paths[i]) by_path.emplace(whole, static_cast<u32>(i));  // (count[7:0] as count)
    }
    auto value = [&](const std::string& p, u64 t, std::string* bits, u64* since) {
        auto it = by_path.find(p);
        if (it == by_path.end() && p.find('.') != std::string::npos) it = by_path.find("TOP." + p);
        if (it == by_path.end()) return false;
        return WaveTabs::bits_at(*v, it->second, t, bits, since);
    };
    auto read = [this](const std::string& f, std::string* t) { return hdl_tools_.hdl_text(f, t); };
    if (path.starts_with("TOP.")) path.erase(0, 4);
    path = no_range(path);
    if (!by_path.contains(path) && !by_path.contains("TOP." + path) && path.ends_with(']')) path.resize(path.rfind('['));  // (a bit of a signal the dump has whole)
    const u64 t = at >= 0 ? static_cast<u64>(at) : WaveTabs::cursor_time(*v);
    const WhyValue y = why_value(*ix, read, value, path, t);
    Doc* d = show_tab("Why " + path.substr(path.rfind('.') + 1), kSvWhy);
    SvTab& tab = *d->sv;
    tab.why_path = path, tab.why_at = static_cast<i64>(t);
    SvOut o;
    o.put("Why " + path + " is " + why_shown(y.value), kStAccent);
    o.put("  \xC2\xB7 at " + std::to_string(t), kStMuted);
    o.end();
    std::string when = "  it took this value at " + std::to_string(y.since);
    if (y.sequential) when += ", at an edge of " + y.clock + (y.sampled + 1 == y.since ? ": its inputs as they were just before it" : ": its inputs as they were then");
    else if (!y.line.empty() && y.why.empty()) when += ": combinational, so as its inputs are now";
    {
        SvAct a;
        a.time = std::to_string(y.since);
        o.put(when, kStMuted);
        o.end(a);
    }
    o.put("  Enter: the line, or why of the signal on it \xC2\xB7 t: go to its time \xC2\xB7 b: back", kStMuted);
    o.end();
    o.end();
    for (const WhyCond& c : y.conds) {
        SvAct a;
        a.file = c.at.file, a.line = c.at.line;
        o.put(!c.known ? "  ? " : c.held ? "  \xE2\x9C\x93 " : "  \xE2\x9C\x97 ", !c.known ? kStWarn : c.held ? kStOk : kStError);
        o.put(c.shown);
        o.put(!c.known ? "   could not be worked out" : c.held ? (c.want ? "   held" : "   did not hold, so the else") : (c.want ? "   did not hold" : "   held, so not the else"), kStMuted);
        o.end(a);
    }
    if (!y.line.empty()) {
        SvAct a;
        a.file = y.at.file, a.line = y.at.line;
        o.put("  \xE2\x96\xB6 ", kStAccent);
        if (!y.at.file.empty()) o.put(leaf(y.at.file) + ":" + std::to_string(y.at.line) + "  ", kStMuted);
        o.put(y.line);
        if (!y.rhs_value.empty()) o.put("   = " + y.rhs_value, kStOk);
        o.end(a);
    }
    if (!y.why.empty()) o.put("  " + y.why, y.line.empty() ? kStError : kStWarn), o.end();
    if (!y.sure && y.why.empty()) o.put("  (not certain: another assignment could have set it, or a condition could not be worked out)", kStWarn), o.end();
    if (!y.held.empty()) {
        SvAct a;
        o.put("  " + y.held, kStMuted);
        o.end(a);
    }
    if (!y.reads.empty() || !y.follow.empty()) {
        o.end();
        o.put(y.reads.empty() ? "Ask why of" : "What it read" + std::string(y.sequential ? " (at " + std::to_string(y.sampled) + ")" : ""), kStAccent);
        o.end();
        std::set<std::string> listed;
        for (const WhyRead& r : y.reads) {
            SvAct a;
            a.path = r.path, a.at = static_cast<i64>(y.sequential ? y.sampled : t);
            o.put("  " + pad(r.name, 20));
            o.put(r.path.empty() ? std::string("(not in the dump)") : why_shown(r.value), r.path.empty() ? kStMuted : x_unknown(r.value) ? kStWarn : kStOk);
            o.end(a);
            listed.insert(r.path);
        }
        for (const std::string& f : y.follow) {
            if (listed.contains(f)) continue;
            SvAct a;
            a.path = f, a.at = static_cast<i64>(t);
            std::string bits;
            u64 since = 0;
            value(f, t, &bits, &since);
            o.put("  \xE2\x86\xB3 " + pad(f, 30));
            o.put(why_shown(bits), x_unknown(bits) ? kStWarn : kStOk);
            o.end(a);
        }
    }
    fill(*d, o, -1);
}

// ---------------------------------------------------------------- valid/ready, a pipeline, a counterexample

namespace {

std::string percent(u64 n, u64 of) {
    char b[16];
    std::snprintf(b, sizeof b, "%3.0f%%", of ? 100.0 * static_cast<double>(n) / static_cast<double>(of) : 0.0);
    return b;
}

}  // namespace

void SvFeature::flow() {
    WaveView* v = hdl_tools_.wave_in_use(nullptr);
    if (!v) return status_.notify("No wave tab open", 1);
    const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
    std::shared_lock lock(w->mu);
    const std::vector<WaveHandshake> hs = wave_handshakes(*w);
    if (hs.empty()) return status_.notify("No handshakes in the dump: no *valid with a *ready beside it", 1);
    const auto [t0, t1] = WaveTabs::stretch(*v);
    struct Row {
        const WaveHandshake* h;
        WaveFlow f;
        std::string clock;
    };
    std::vector<Row> rows;
    std::map<i64, std::vector<u64>> edges;
    for (const WaveHandshake& h : hs) {
        const std::string scope = h.name.substr(0, h.name.rfind('.') == std::string::npos ? 0 : h.name.rfind('.'));
        const i64 c = wave_clock_near(*w, scope);
        if (c < 0) continue;
        if (!edges.contains(c)) edges[c] = wave_edges(*w, static_cast<u32>(c));
        rows.push_back({&h, wave_flow(*w, h, edges[c], t0, t1), w->path(static_cast<u32>(c))});
    }
    if (rows.empty()) return status_.notify("No clock in the dump for its handshakes (a signal named clk)", 1);
    Doc* d = show_tab("Valid/ready throughput", kSvFlow);
    SvOut o;
    o.put("Valid/ready throughput", kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(rows.size()) + (rows.size() == 1 ? " handshake" : " handshakes") + ", " + w->time_text(t0) + " to " + w->time_text(t1), kStMuted);
    o.end();
    o.put("  each cycle a transfer (valid and ready), a stall (valid, not ready: back-pressure), starved (ready, not valid) or idle \xC2\xB7 Enter: the longest stall", kStMuted);
    o.end();
    o.end();
    size_t wide = 12;
    for (const Row& r : rows) wide = std::max(wide, r.h->name.size() + 2);
    o.put("  " + pad("handshake", wide) + pad("cycles", 8) + pad("transfers", 11) + pad("stalled", 9) + pad("starved", 9) + pad("idle", 7) + "longest stall", kStMuted);
    o.end();
    for (const Row& r : rows) {
        SvAct a;
        if (r.f.longest) a.time = std::to_string(r.f.longest_at);
        o.put("  " + pad(r.h->name, wide));
        o.put(pad(std::to_string(r.f.cycles), 8), kStMuted);
        o.put(pad(percent(r.f.transfers, r.f.cycles), 11), kStOk);
        o.put(pad(percent(r.f.stalls, r.f.cycles), 9), r.f.stalls * 4 > r.f.cycles ? kStError : kStPlain);
        o.put(pad(percent(r.f.starves, r.f.cycles), 9), r.f.starves * 4 > r.f.cycles ? kStWarn : kStPlain);
        o.put(pad(percent(r.f.idles, r.f.cycles), 7), kStMuted);
        o.put(r.f.longest ? std::to_string(r.f.longest) + (r.f.longest == 1 ? " cycle at " : " cycles at ") + w->time_text(r.f.longest_at) : std::string("none"), kStMuted);
        o.end(a);
    }
    // The stage that limits: in a scope, one handshake back-pressured (its input) while another starves (its output).
    std::map<std::string, std::vector<const Row*>> by_scope;
    for (const Row& r : rows) by_scope[r.h->name.substr(0, r.h->name.rfind('.') == std::string::npos ? 0 : r.h->name.rfind('.'))].push_back(&r);
    bool said = false;
    for (const auto& [scope, rs] : by_scope) {
        const Row* in = nullptr;
        const Row* out = nullptr;
        for (const Row* r : rs) {
            if (r->f.stalls * 5 >= r->f.cycles && (!in || r->f.stalls > in->f.stalls)) in = r;
            if (r->f.starves * 5 >= r->f.cycles && (!out || r->f.starves > out->f.starves)) out = r;
        }
        if (!in || !out || in == out) continue;
        if (!said) o.end(), said = true;
        o.put("  \xE2\x96\xB6 " + (scope.empty() ? std::string("the top") : scope), kStError);
        o.put(" limits the flow: " + in->h->name + " is held back " + percent(in->f.stalls, in->f.cycles) + " of cycles while " + out->h->name + " starves " +
                  percent(out->f.starves, out->f.cycles),
              kStMuted);
        o.end();
    }
    fill(*d, o, -1);
}

void SvFeature::pipeline() {
    WaveView* v = hdl_tools_.wave_in_use(nullptr);
    if (!v) return status_.notify("No wave tab open", 1);
    const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
    // The stages, as .blit/pipeline.txt names them (beside the dump, else in the project).
    const std::string dump = WaveTabs::path(*v);
    const std::string here = dump.substr(0, dump.rfind('/') == std::string::npos ? 0 : dump.rfind('/'));
    const std::string* root = workspace_.open_folder();
    std::string spec_path = here + "/.blit/pipeline.txt", text;
    if (!fs_read(spec_path, &text) && root) {
        spec_path = *root + "/.blit/pipeline.txt";
        fs_read(spec_path, &text);
    }
    // (None, or one with nothing in it yet but comments, as its template has: the guess goes after them.)
    bool none = true;
    for (size_t at = 0; at < text.size() && none; at = text.find('\n', at) == std::string::npos ? text.size() : text.find('\n', at) + 1) {
        const size_t word = text.find_first_not_of(" \t\r", at);
        none = word == std::string::npos || text[word] == '\n' || text[word] == '#';
    }
    if (none) {
        // (none: one written from the dump's *valid signals that have a pc, id or tag beside them, to edit)
        std::string guess = !text.empty() ? text + (text.ends_with('\n') ? "" : "\n") : "# The pipeline's stages for \"Show the pipeline diagram from the waves\", in order:\n# stage NAME VALID ID   (ID: the PC, or a tag, the stage holds)\n# clock PATH\n";
        {
            std::shared_lock lock(w->mu);
            for (u32 x = 0; x < w->vars.size(); ++x) {
                const std::string n = w->vars[x].name;
                if (!n.ends_with("valid") || w->vars[x].width != 1) continue;
                const std::string start = n.substr(0, n.size() - 5);
                for (const u32 y : w->scopes[w->vars[x].scope].vars)
                    for (const std::string_view id : {"pc", "id", "tag"})
                        if (w->vars[y].name == start + std::string(id)) {
                            std::string stage = start;
                            while (!stage.empty() && stage.back() == '_') stage.pop_back();
                            guess += "stage " + (stage.empty() ? std::string("S") : stage) + " " + w->path(x) + " " + w->path(y) + "\n";
                        }
            }
            if (const i64 c = wave_clock_near(*w, {}); c >= 0) guess += "clock " + w->path(static_cast<u32>(c)) + "\n";
        }
        std::string err;
        if (!fs_mkdirs(spec_path.substr(0, spec_path.rfind('/')), &err) || !fs_write(spec_path, guess, &err)) return status_.notify("Could not write " + spec_path + ": " + err, 1);
        docs_.open_file(spec_path.c_str());
        return status_.notify("Name the pipeline's stages in .blit/pipeline.txt (one guessed from the dump), then show the diagram again");
    }
    WavePipeSpec spec;
    std::string why;
    WavePipe p;
    {
        std::shared_lock lock(w->mu);
        if (!wave_pipe_spec(*w, text, &spec, &why)) return status_.notify(".blit/pipeline.txt: " + why, 1);
        const auto [t0, t1] = WaveTabs::stretch(*v);
        p = wave_pipe(*w, spec, t0, t1);
    }
    if (p.insns.empty()) return status_.notify("No stage was ever valid at a clock edge", 1);
    Doc* d = show_tab("Pipeline", kSvPipe);
    SvTab& tab = *d->sv;
    tab.col_times = p.times;
    tab.kanata = wave_pipe_kanata(p, spec);
    tab.kanata_path = dump.substr(0, dump.rfind('.')) + ".kanata.log";
    SvOut o;
    std::string names;
    for (const WavePipeStage& s : spec.stages) names += (names.empty() ? "" : " ") + s.name;
    o.put("Pipeline", kStAccent);
    o.put("  \xC2\xB7 " + std::to_string(spec.stages.size()) + " stages (" + names + "), " + std::to_string(p.insns.size()) + " instructions over " +
              std::to_string(p.times.size()) + " cycles of " + w->path(spec.clock),
          kStMuted);
    o.end();
    o.put("  Enter: the wave cursor to the cycle under it \xC2\xB7 k: write it as Kanata's log, for Konata", kStMuted);
    o.end();
    o.end();
    // (a stage a letter: its name's first, else its number)
    std::vector<char> mark;
    for (size_t k = 0; k < spec.stages.size(); ++k) {
        char c = spec.stages[k].name.empty() ? static_cast<char>('0' + k % 10) : spec.stages[k].name[0];
        if (std::ranges::find(mark, c) != mark.end()) c = static_cast<char>('0' + k % 10);
        mark.push_back(c);
    }
    char idb[32];
    size_t idw = 12;  // (the widest id's, and a space after it)
    for (const WavePipeInsn& in : p.insns) idw = std::max(idw, static_cast<size_t>(std::snprintf(idb, sizeof idb, "0x%llx", static_cast<unsigned long long>(in.id))) + 1);
    tab.col0 = static_cast<u32>(2 + idw);
    std::string ruler(tab.col0, ' ');
    for (size_t c = 0; c < p.times.size(); c += 5) {
        const std::string n = std::to_string(c);
        ruler.resize(tab.col0 + 2 * c, ' ');
        ruler += n;
    }
    o.put(ruler, kStMuted);
    o.end();
    for (const WavePipeInsn& in : p.insns) {
        std::snprintf(idb, sizeof idb, "0x%llx", static_cast<unsigned long long>(in.id));
        o.put("  " + pad(idb, idw), in.retired ? kStPlain : kStMuted);
        std::string cells(2 * in.first, ' ');
        i32 was = -1;
        for (const i32 s : in.stage) {
            cells += s < 0 ? '-' : (s == was ? static_cast<char>(std::tolower(static_cast<unsigned char>(mark[static_cast<size_t>(s)]))) : mark[static_cast<size_t>(s)]);
            cells += ' ';
            was = s;
        }
        o.put(cells, in.retired ? kStOk : kStWarn);
        if (!in.retired && in.first + in.stage.size() < p.times.size()) o.put(" flushed", kStError);
        SvAct a;
        a.time = std::to_string(p.times[in.first]);
        o.end(a);
    }
    o.end();
    o.put("  a capital: the cycle it entered the stage; lower case: it stayed (a stall)", kStMuted);
    o.end();
    fill(*d, o, -1);
}

void SvFeature::explain(const std::string& given) {
    WaveView* v = hdl_tools_.wave_in_use(nullptr);
    if (!v) return status_.notify("No wave tab open", 1);
    const std::string dump = WaveTabs::path(*v);
    std::string text = given, block_clock, where;
    bool comb = false;
    if (text.empty()) {
        const auto it = cex_props_.find(dump);
        if (it == cex_props_.end()) {
            status_.ask("The failed assertion: file:line, or the property (req |-> ##2 ack)", {}, [this](const std::string& s) {
                if (!s.empty()) explain(s);
            });
            return;
        }
        text = it->second.first + ":" + std::to_string(it->second.second);
    }
    // file:line: the assertion's statement there.
    if (const size_t c = text.rfind(':'); c != std::string::npos && c + 1 < text.size() && std::all_of(text.begin() + static_cast<std::ptrdiff_t>(c) + 1, text.end(), [](char x) { return std::isdigit(static_cast<unsigned char>(x)); })) {
        std::string src;
        const std::string file = text.substr(0, c);
        if (!hdl_tools_.hdl_text(file, &src) && !fs_read(file, &src)) return status_.refuse("Could not read " + file);
        where = file.substr(file.rfind('/') + 1) + ":" + text.substr(c + 1);
        text = wave_property_at(src, static_cast<u32>(std::atoi(text.c_str() + c + 1)), &block_clock, &comb);
        if (text.empty()) return status_.refuse("No assertion at " + where);
    }
    WaveProperty prop;
    std::string why;
    if (!wave_property(text, &prop, &why)) return status_.refuse(why);
    if (prop.clock.empty() && !block_clock.empty()) {
        prop.edge = block_clock.starts_with("negedge") ? -1 : 1;
        prop.clock = block_clock.substr(8);
    }
    prop.comb = comb;
    const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
    WaveExplained ex;
    {
        std::shared_lock lock(w->mu);
        const u64 cursor = WaveTabs::cursor_time(*v);
        ex = wave_explain(*w, prop, {}, cursor ? cursor : w->end);  // (no cursor placed: the whole run)
    }
    Doc* d = show_tab("Why the assertion failed", kSvExplain);
    SvOut o;
    o.put("Why it failed", kStAccent);
    o.put("  \xC2\xB7 " + (where.empty() ? std::string("the property given") : where) + (ex.failed ? ", its attempt from cycle " + std::to_string(ex.from) + " (" + w->time_text(ex.from_time) + ") to cycle " + std::to_string(ex.to) + " (" + w->time_text(ex.to_time) + ")" : std::string()), kStMuted);
    o.end();
    o.put("  " + (prop.ante.empty() ? prop.cons : prop.ante + " |-> " + (prop.delay ? "##" + std::to_string(prop.delay) + " " : std::string()) + prop.cons), kStPlain);
    o.end();
    o.put("  each value marked is one whose flip alone would make it pass \xC2\xB7 Enter: the wave cursor there \xC2\xB7 w: why that signal had that value", kStMuted);
    o.end();
    o.end();
    std::vector<std::pair<std::string, std::string>> flags;
    for (const WaveCause& c : ex.causes) {
        SvAct a;
        a.time = std::to_string(c.time);
        a.path = c.path;
        a.at = static_cast<i64>(prop.comb || !c.time ? c.time : c.time - 1);  // (its value as the edge read it)
        o.put("  \xE2\x97\x8F ", kStError);
        o.put(c.path.substr(c.path.rfind('.') + 1) + " was " + c.value, kStPlain);
        o.put("  at cycle " + std::to_string(c.cycle) + " (" + w->time_text(c.time) + ")", kStMuted);
        o.end(a);
        flags.emplace_back(std::to_string(c.time), "\xE2\x97\x8F " + c.path.substr(c.path.rfind('.') + 1) + "=" + c.value);
    }
    if (!ex.why.empty()) o.put("  " + ex.why, ex.failed ? kStWarn : kStError), o.end();
    if (!flags.empty()) WaveTabs::set_flags(*v, flags);
    fill(*d, o, -1);
}

// ---------------------------------------------------------------- keys

void SvFeature::go_source(const SvAct& act, const std::string& near) {
    const std::string* root = workspace_.open_folder();
    if (act.file.empty() || !act.line) return status_.notify("This line names no place in a source");
    std::string f = act.file;
    if (fs_kind(f) != 1) f = source_of(f, near, root ? *root : std::string(), hdl_tools_.hdl_project_list().get());
    if (f.empty()) return status_.notify("No " + act.file + " here", 1);
    docs_.go_to(f, act.line, 0);
}

void SvFeature::go_time(const SvAct& act) {
    if (act.time.empty()) return status_.notify("This line has no time");
    TextPlace tp;
    if (!place_in_text(act.time, 0, &tp, true) || !tp.time) {
        char* end = nullptr;
        const unsigned long long n = std::strtoull(act.time.c_str(), &end, 10);
        if (end == act.time.c_str()) return status_.notify("Not a time: " + act.time, 1);
        tp = {};
        tp.time = true, tp.digits = n;
    }
    if (!hdl_tools_.wave_go_time(tp)) status_.notify("No wave tab open, or " + act.time + " is not in its dump", 1);
}

bool SvFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->sv || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    if (!panels_.view_keys()) return false;
    SvTab& t = *d->sv;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const SvAct* a = line < t.acts.size() ? &t.acts[line] : nullptr;
    auto took = [&] {
        panels_.key_taken();
        status_.redraw();
        return true;
    };
    const std::string* root = workspace_.open_folder();
    const bool enter = (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift;
    switch (t.kind) {
        case kSvRegress:
        case kSvCompare: {
            const RegressRun& run = t.kind == kSvCompare || !(t.live && svui_ && svui_->reg) ? t.run : svui_->reg->run;
            const RegressJob* j = a && a->job >= 0 && static_cast<size_t>(a->job) < run.jobs.size() ? &run.jobs[static_cast<size_t>(a->job)] : nullptr;
            if (enter) {
                if (!j) return took();
                if (fs_kind(j->log) != 1) return status_.notify("No log for " + j->id + (j->state == JobState::kWaiting ? ": it has not run" : "")), took();
                log_open(j->log, "Log: " + j->id, j->error_line);  // (at its first error's line)
                return took();
            }
            if (t.kind != kSvRegress) return false;
            if (k.key == SDLK_R && !shift) {  // (the job again, in the output terminal, exactly)
                if (j) job_again(*j);
                return took();
            }
            if (k.key == SDLK_R && shift) {  // (every failed job again, as a run of its own)
                std::vector<RegressJob> again;
                for (const RegressJob& x : run.jobs)
                    if (x.state == JobState::kFailed) again.push_back(x);
                if (again.empty()) return status_.notify("No job failed"), took();
                const u32 workers = svui_ && svui_->reg ? svui_->reg->workers : 0;
                const u32 timeout = svui_ && svui_->reg ? svui_->reg->timeout : 0;
                const std::string submit = svui_ && svui_->reg ? svui_->reg->submit : std::string();
                regress_launch(std::move(again), run.name + " (failed again)", run.file, workers, timeout, submit);
                return took();
            }
            if (k.key == SDLK_S && !shift) return regress_stop(), took();
            if (k.key == SDLK_A && !shift) return matrix_show(), took();
            if (k.key == SDLK_V && !shift) return cov_of_jobs(run), took();
            if (k.key == SDLK_F && !shift) {
                t.failed_only = !t.failed_only;
                regress_fill(*d);
                return took();
            }
            if (k.key == SDLK_C && !shift) {
                if (!root) return took();
                std::vector<std::string> runs, items;
                for (const FsEntry& e : fs_list(*root + "/.blit/regress"))
                    if (!e.dir && e.name.ends_with(".json")) runs.push_back(*root + "/.blit/regress/" + e.name);
                std::ranges::reverse(runs);
                std::erase_if(runs, [&](const std::string& p) { return svui_ && svui_->reg && p == svui_->reg->json && t.live; });
                std::erase(runs, t.kept);
                if (runs.empty()) return status_.notify("No other kept run to compare with"), took();
                for (const std::string& p : runs) {
                    std::string text;
                    RegressRun r;
                    if (fs_read(p, &text, 16u << 20) && regress_run_read(text, &r)) items.push_back(r.started + "  " + r.name);
                    else items.push_back(leaf(p));
                }
                status_.choose("Compare with the run", items, [this, runs, doc = d->id](int i) {
                    if (i >= 0 && static_cast<size_t>(i) < runs.size()) regress_compare_with(doc, runs[static_cast<size_t>(i)]);
                });
                return took();
            }
            return false;
        }
        case kSvLog: {
            if (enter) return a ? (go_source(*a, folder(t.path)), took()) : took();
            if (k.key == SDLK_T && !shift) return a ? (go_time(*a), took()) : took();
            if (k.key == SDLK_V && !shift) {
                t.least = t.least == LogSev::kNone ? LogSev::kInfo : t.least == LogSev::kInfo ? LogSev::kWarning : t.least == LogSev::kWarning ? LogSev::kError : LogSev::kNone;
                log_fill(*d);
                return took();
            }
            if ((k.key == SDLK_C || k.key == SDLK_I) && !shift) {
                const bool comp = k.key == SDLK_C;
                std::vector<std::string> items = {"(all)"};
                std::set<std::string> seen;
                for (const LogLine& l : t.parsed) {
                    const std::string& v = comp ? l.component : l.id;
                    if (!v.empty() && seen.insert(v).second) items.push_back(v);
                }
                if (items.size() == 1) return status_.notify(comp ? "No UVM components in the log" : "No UVM ids in the log"), took();
                const u64 id = d->id;
                status_.choose(comp ? "Only the component" : "Only the id", items, [this, id, items, comp](int i) {
                    Doc* dd = docs_.find_doc(id);
                    if (!dd || !dd->sv || i < 0) return;
                    (comp ? dd->sv->component : dd->sv->id) = i == 0 ? std::string() : items[static_cast<size_t>(i)];
                    log_fill(*dd);
                });
                return took();
            }
            if (k.key == SDLK_F && shift) {
                t.least = LogSev::kNone, t.component.clear(), t.id.clear();
                log_fill(*d);
                return took();
            }
            if (k.key == SDLK_D && !shift) {
                const std::string a2 = t.path;
                status_.ask_file("Compare " + leaf(a2) + " (times and seeds masked) with", folder(a2) + "/", [this, a2](const std::string& chosen) {
                    if (!chosen.empty()) log_diff(a2, full_path(chosen));
                });
                return took();
            }
            if (k.key == SDLK_A && !shift) {
                std::string text;
                for (const std::string& l : t.lines) text += l + "\n";
                asserts_show(text, leaf(t.path));
                return took();
            }
            if (k.key == SDLK_X && !shift) {
                std::string text;
                for (const std::string& l : t.lines) text += l + "\n";
                rand_explain(text, leaf(t.path));
                return took();
            }
            return false;
        }
        case kSvMatrix: return matrix_key(*d, k) && took();
        case kSvAsserts:
            if (enter) return a ? (go_source(*a, folder(t.path)), took()) : took();
            if (k.key == SDLK_T && !shift) return a ? (go_time(*a), took()) : took();
            return false;
        case kSvCov:
            return cov_key(*d, a, k) && took();
        case kSvRand:
            if (enter) return a ? (go_source(*a, folder(t.path)), took()) : took();
            if (k.key == SDLK_P && !shift) return rand_preview(d->id), took();
            return false;
        case kSvWhy:
            if (enter) {
                if (!a) return took();
                if (!a->path.empty()) {
                    t.trail.emplace_back(t.why_path, t.why_at);
                    const std::vector<std::pair<std::string, i64>> trail = t.trail;
                    why_failed(a->path, a->at);
                    if (Doc* dd = svui_ && svui_->tab_ids[kSvWhy] ? docs_.find_doc(svui_->tab_ids[kSvWhy]) : nullptr; dd && dd->sv) dd->sv->trail = trail;
                    return took();
                }
                return go_source(*a, folder(t.path)), took();
            }
            if (k.key == SDLK_T && !shift) return a ? (go_time(*a), took()) : took();
            if (k.key == SDLK_B && !shift) {
                if (t.trail.empty()) return status_.notify("Nothing before this"), took();
                std::vector<std::pair<std::string, i64>> trail = t.trail;
                const auto back = trail.back();
                trail.pop_back();
                why_failed(back.first, back.second);
                if (Doc* dd = svui_ && svui_->tab_ids[kSvWhy] ? docs_.find_doc(svui_->tab_ids[kSvWhy]) : nullptr; dd && dd->sv) dd->sv->trail = trail;
                return took();
            }
            return false;
        case kSvFlow:
            if (enter) return a ? (go_time(*a), took()) : took();
            return false;
        case kSvPipe:
            if (enter) {
                const u64 at = d->ed.cursor() - d->ed.buf.line_start(line);
                if (at >= t.col0 && (at - t.col0) / 2 < t.col_times.size()) {
                    SvAct x;
                    x.time = std::to_string(t.col_times[(at - t.col0) / 2]);
                    go_time(x);
                } else if (a) {
                    go_time(*a);
                }
                return took();
            }
            if (k.key == SDLK_K && !shift) {
                std::string err;
                if (!fs_write(t.kanata_path, t.kanata, &err)) return status_.notify("Could not write " + t.kanata_path + ": " + err, 1), took();
                status_.notify("Wrote " + leaf(t.kanata_path) + ": open it in Konata");
                return took();
            }
            return false;
        case kSvExplain:
            if (enter) return a ? (go_time(*a), took()) : took();
            if (k.key == SDLK_W && !shift) {
                if (a && !a->path.empty()) why_failed(a->path, a->at);
                return took();
            }
            return false;
        case kSvRegs:
            if (enter) return a ? (go_source(*a, folder(t.path)), took()) : took();
            if (k.key == SDLK_S && !shift) return regs_write(false), took();
            if (k.key == SDLK_H && !shift) return regs_write(true), took();
            return false;
        default:
            if (enter) return a ? (go_source(*a, folder(t.path)), took()) : took();
            return false;
    }
}

// ---------------------------------------------------------------- the tests

std::string SvFeature::dump_text() {
    Doc* d = docs_.front_doc();
    if (d && !d->sv && svui_) {  // (a source: the coverage after its lines, as last drawn)
        const auto it = svui_->notes.find(d->id);
        if (it == svui_->notes.end() || it->second.texts.empty()) return "no notes";
        std::string out = "notes";
        for (const std::string& t : it->second.texts) out += " | " + t;
        return out;
    }
    if (!d || !d->sv) return "no SystemVerilog tab";
    std::string out = d->title;
    const Buffer& b = d->ed.buf;
    for (u64 l = 0; l < b.line_count(); ++l) {
        const u64 s = b.line_start(l);
        std::string text = b.text(s, d->ed.line_end(l) - s);
        while (!text.empty() && text.back() == ' ') text.pop_back();
        // (runs of spaces as one, for the tests to read)
        std::string tidy;
        for (const char c : text)
            if (!(c == ' ' && !tidy.empty() && tidy.back() == ' ')) tidy += c;
        out += " | " + tidy;
    }
    if (d->sv->kind == kSvMatrix) out += " | at the cursor: " + matrix_said(*d);
    return out;
}

bool SvFeature::busy() const {
    if (!svui_) return false;
    if (svui_->reg && !svui_->reg->done) return true;
    if (svui_->cov_load || svui_->cov_looking) return true;
    if (svui_->again_waits || (svui_->checks && svui_->checks->reading)) return true;
    if ((svui_->rand_engine && svui_->rand_engine->running()) || svui_->rand_pending) return true;
    return false;
}

}  // namespace blit

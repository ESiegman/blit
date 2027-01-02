// Building in the app (builds.hpp has the build's state and logic): the
// Build tab's folder, the output terminal a task runs in (in the
// terminals' split, its tabs among the app's), what a task's command may
// name from the file in front, a place gone to, the build's underlines in
// the text, and the rest of blit lent to it (BuildUi, its Host).
#include <SDL3/SDL.h>

#include <cctype>
#include <cmath>

#include "appasicflow.hpp"
#include "app.hpp"
#include "appbinary.hpp"
#include "appcommands.hpp"
#include "apppanel.hpp"
#include "apppgo.hpp"
#include "appterm.hpp"
#include "appdebug.hpp"
#include "applsp.hpp"
#include "appflash.hpp"
#include "appfirmware.hpp"
#include "appserial.hpp"
#include "appgit.hpp"
#include "appprofile.hpp"
#include "appasm.hpp"
#include "appcxxtools.hpp"
#include "appcpp.hpp"
#include "apptest.hpp"
#include "appcmake.hpp"
#include "appbazel.hpp"
#include "appspack.hpp"
#include "appmatlab.hpp"
#include "appsv.hpp"
#include "appfpgaresults.hpp"
#include "apphdl.hpp"
#include "appslurm.hpp"
#include "appsim.hpp"
#include "appfuzz.hpp"
#include "appflashlayout.hpp"
#include "appartifacts.hpp"
#include "appruns.hpp"
#include "runfeed.hpp"
#include "sweepagain.hpp"
#include "appfpgamsg.hpp"
#include "appvariant.hpp"
#include "appcrash.hpp"
#include "apppio.hpp"
#include "appcmdbench.hpp"
#include "appcoz.hpp"
#include "appliterate.hpp"
#include "appomniprobe.hpp"
#include "apppython.hpp"
#include "debugger.hpp"
#include "pathmap.hpp"
#include "termtabs.hpp"
#include "trust.hpp"
#include "builds.hpp"
#include "remarkheat.hpp"
#include "flash.hpp"
#include "fpgaresults.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

struct App::BuildUi final : Builds::Host {
    App& app;
    Builds builds;

    explicit BuildUi(App& a) : app(a), builds(*this, a.build_counts_) {}

    TabLooks looks() override { return app.tab_looks(); }
    void redraw() override { app.dirty_ = true; }
    void frame() override { app.frame(); }
    bool front() override { return app.front_; }
    bool toolbar() override { return app.studio_on(); }
    std::string root() override { return app.build_root(); }
    std::string run_elsewhere(const std::string& what) override { return app.run_elsewhere(what); }
    std::string machine_refuses(const std::string& what, const std::string& root, bool down_only) override { return app.machine_refuses(what, root, down_only); }
    bool several_folders() override { return app.panel_has_extras(); }
    TaskVars vars() override { return app.build_vars(); }
    bool notify_runs() override { return app.cfg_.build_notify; }
    void system_say(const std::string& title, const std::string& body, u64 doc) override { app.system_say(title, body, doc); }
    bool inline_problems() override { return app.cfg_.lsp_inline; }
    void notify(const std::string& text, int level) override { app.notify(text, level); }
    void unnotify_starting(const std::string& start) override { app.unnotify_starting(start); }
    bool hardware_armed(const std::string& what) override { return app.hardware_armed(what); }
    bool confirm(const std::string& question, const std::string& yes) override { return app.confirm(question, yes.c_str()); }
    void choose_item(const std::string& title, std::vector<std::string> items, std::function<void(int)> chose) override { app.find_choose_item(title, std::move(items), std::move(chose)); }
    void open_path(const std::string& path) override { app.open_path(path.c_str()); }
    bool go_to_place(const std::string& path, u32 line, u32 col) override { return app.go_to_place(path, line, col); }
    Editor* editor_of(u64 doc) override {
        Doc* d = app.find_doc_any(doc);  // (the last run's terminal, hidden or not: the next takes its place)
        return d ? &d->ed : nullptr;
    }
    int panel_px() override { return app.panel_px(); }
    int panel_tab() override { return app.panel_tab(); }
    void panel_toggle() override { app.panel_toggle(); }
    void panel_show_build() override { app.panel_show_build(); }
    void panel_show_problems() override { app.panel_show_problems(); }
    void panel_problem_seen(size_t i) override { app.panel_problem_seen(i); }
    u64 open_run(u64 near, u64 old, const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems, const BuildTask* task) override {
        app.cxx_tools().cache_stats_before(dir, cmd);  // (a compiler cache's hits, counted from before it starts: appcxxtools.cpp)
        const u64 doc = app.build_terminal(near, old, dir, cmd, title, problems, task);
        if (doc) app.cxx_tools().cache_stats_start(doc);
        return doc;
    }
    bool close_tab(u64 doc) override {
        Pane* p = nullptr;
        size_t at = 0;
        if (!app.find_doc(doc, &p, &at)) return false;
        Pane* const keep = app.pane_;
        app.pane_ = p;
        app.tab_close(at, true);  // (and its program)
        bool still = false;
        for (const std::unique_ptr<Pane>& q : app.panes_) still |= q.get() == keep;
        app.pane_ = still ? keep : app.panes_.front().get();
        return true;
    }
    void term_stop(u64 doc, bool hard) override { app.terms().stop(doc, hard); }
    i64 term_pid(u64 doc) override { return app.terms().pid(doc); }
    bool term_lines(u64 doc, TermLines* out) override {
        const Doc* d = app.find_doc(doc);
        return d && d->term && app.terms().lines(*d, out);
    }
    void term_sync() override { app.term_sync(); }
    bool save_file(const std::string&) override {
        const Doc* d = app.build_file_doc();
        if (!d || !d->ed.modified()) return true;
        const u64 id = d->id;
        app.save_docs({id});  // (to another machine: on its way, still changed here till then)
        d = app.find_doc(id);
        return d && !d->ed.modified();
    }
    bool file_open(const std::string& path) override {
        Pane* p = nullptr;
        size_t i = 0;
        return app.find_open(path, &p, &i);
    }
    void script_build(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* tasks) override { app.script_build(root, files, tasks); }
    std::vector<std::string> script_hidden_builds() override { return app.script_hidden_builds(); }
    void script_build_event(bool done, const std::string& name, const std::string& kind, const std::string& command, int status, u32 errors, u32 warnings, bool stopped, double seconds) override {
        app.script_build_event(done, name, kind, command, status, errors, warnings, stopped, seconds);
        if (done) app.testing().task_ended(name, status, stopped);
    }
    std::function<void(std::vector<BuildProblem>*)> remarks_order() override {
        return [heat = line_heat(app.profiling().prof_shown())](std::vector<BuildProblem>* found) {
            remarks_by_heat(found, heat.get(), [](const std::string& file, std::string* text) { return fs_read(file, text, u64{64} << 20); });
        };
    }
    void config_taken(const BuildTask& t, const std::string& cwd) override {
        // (where it is written, for the Debug tab: "inventory (run.json)")
        const std::string where = t.system == "Run" ? "run.json" : t.system == "VS Code" ? "launch.json" : t.system;
        const std::string name = t.config && (t.system == "CMake" || t.system == "Cargo") && t.name.starts_with("Run ") ? t.name.substr(4) : t.name;  // (CMake's target, Cargo's program)
        app.dbg().debug_take(t.program, t.args, cwd, t.env, t.debug, name + (where.empty() ? std::string() : " (" + where + ")"));
        app.profiling().prof_take(t.program, t.args, cwd, t.env, t.matlab, !app.build_chosen_auto(), t.name);  // (blit's default leaves a program given to the Profile tab)
    }
    bool python_for(const std::string& dir, std::string* python, std::function<void()> then) override {
        if (const std::optional<PyFound> f = app.python().known(dir)) return *python = f->command, true;
        if (then) app.python().when(dir, std::move(then));
        return false;
    }
    void folder_left(const std::string& was, const std::string& now) override { app.profiling().folder_left(was, now); }
    bool trusted_for(const std::string& root, const BuildTask& t) override { return app.trusted_for(root, t); }
    void flash_task(const BuildTask& t) override { app.flashing().board(FlashMode::kFlash, false, {}, &t); }
    void flash_ended(u64 doc, bool ok, const std::string& kind) override { app.flashing().ended(doc, ok, kind); }
    void firmware_monitor(const BuildTask& t) override { app.firmware().monitor(t); }
    void board_borrow(const BuildTask& t, std::function<void(const std::string&)> go) override { app.firmware().borrow(t, std::move(go)); }
    void board_run(u64 doc) override { app.firmware().running(doc); }
    void board_run_ended(u64 doc, bool well) override { app.firmware().ended(doc, well); }
    void run_failed(u64 doc) override { app.build_show_first_problem(doc); }
    void debug_target(std::string* program, std::string* args, std::string* cwd) override { app.debug().target(program, args, cwd); }
    void ask_text(const std::string& prompt, const std::string& typed, AskTake answer) override {
        app.find_choose(kFindInput, prompt, typed, std::move(answer));
    }
    void run_crashed(const std::string& cmd, const std::string& dir, const std::string& how, i64 started_at) override { app.cpp_depth().run_crashed(cmd, dir, how, started_at); }
    void sim_ended(u64 doc, const std::string& dir, const std::string& cmd, i64 started_at) override { app.sim_runs().ended(doc, dir, cmd, started_at); }
    void fpga_began(u64 doc, const std::string& key, const std::string& kind, const std::string& cmd, const std::string& dir, i64 started_at) override {
        app.fpga_runs().began(doc, key, kind, cmd, dir, started_at);
        app.asic_flow().began(cmd, dir, started_at);
    }
    void fpga_ended(u64 doc, const std::string& key, const std::string& name, const std::string& dir, i64 started_at, u32 errors, u32 warnings) override {
        app.fpga_runs().ended(doc, key, name, dir, started_at, errors, warnings);
    }
    void gpu_run_ended(u64 doc, const std::string& dir, const std::string& cmd, int status, bool stopped, i64 started_at) override { app.assembly().gpu_run_ended(doc, dir, cmd, status, stopped, started_at); }
    void bench_ended(u64 doc, const std::string& dir, const std::string& cmd, const std::string& name, i64 started_at) override {
        if (app.cmd_bench().ended(dir, name, cmd)) return;
#if BLIT_DEV  // (appbenchres.cpp: Debug builds only)
        app.variants().bench_task_ended(doc, dir, cmd, name, started_at);
#else
        (void)doc, (void)dir, (void)cmd, (void)name, (void)started_at;
#endif
    }
    void run_ended(const std::string& dir, const std::string& cmd, const std::string& name, int status, i64 started_at) override {
        app.variants().prov_ended(dir, cmd, name, status, started_at, app.builds().env_values());
        app.fuzz().ended(dir, name, status);
        app.coz().ended(dir, name, status);
        app.omniprobe().ended(dir, name, status);
    }
    void run_over(const RunOver& o) override {
        std::string whose;
        const std::vector<std::string> env = app.builds().env_values(o.name, &whose);
        app.runs().over(o, env, whose);
        if (!o.stopped) app.flash_layout().built(o.kind, o.log, o.status, o.started_at);
        if (o.kind == "synthesis" || (o.kind.empty() && !fpga_tool(o.cmd).empty())) app.flashing().synthesis_over(o.name, o.status == 0 && !o.stopped);
        if (o.status == 0 && !o.stopped) app.artifacts().built(o.name, o.kind, o.dir);
        // (A task's: a command that is none, such as a commit built in a copy, has no `cmd`.)
        if (o.status == 0 && !o.stopped && !o.cmd.empty() && feed_kind(o.kind, o.name, o.cmd) == "build") app.binary().built(app.runs().program_made(), o.started_at);
    }
    void run_closed(u64 doc) override { app.run_closed(doc); }
    void test_ended(u64 doc) override { app.testing().ended(doc); }
    void test_output(const std::string& task, const std::string& key, const std::vector<BuildScan::TestResult>& results) override { app.testing().output(task, key, results); }
    bool ran_there(const std::string& dir) override { return app.ran_there(dir); }
    void git_look() override { app.git().command("look", {}); }
    std::vector<BuildJobRow> jobs() override { return app.slurm().jobs_drawn(); }
    void job_ask(const std::string& key, JobAsk what) override { app.slurm().job_ask(key, what); }
    void jobs_again() override { app.slurm().jobs_again(); }
};

void App::build_create() { buildui_ = std::make_shared<BuildUi>(*this); }
Builds& App::builds() const { return buildui_->builds; }

// (With folders added beside the first: the one the file in front is in,
// as the Git tab follows it.)
std::string App::build_root() const {
    const std::string* root = panel_root();
    if (root && panel_has_extras()) return front_folder();
    return root ? *root : default_workdir();
}

// A command run in the build's output terminal: in the terminals' split
// below the text (appterm.cpp: shown again if it was hidden, made the first
// time), by the last run's (`near`), `old`'s tab closed after (a run still
// going there is ended). The keyboard stays where it was (but on a program
// a task types into: menuconfig). Its output is read with init.lua's
// patterns that `problems` names (all of them, when it names none).
u64 App::build_terminal(u64 near, u64 old, const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems, const BuildTask* task) {
    Pane* const editing = pane_;
    Pane* into = nullptr;
    if (!near || !find_doc(near, &into)) into = dock_show(editing);
    if (!into) into = editing;  // (no room for another split)
    pane_ = into;
    const CrashOptions crash = crash_decode().options(task, cmd);
    // (A flash's tool's command first, dim: what writes the chip, seen.)
    const std::string hint = task && !task->shown.empty() ? "$ " + task->shown : std::string();
    const u64 doc = term_open(dir, matlab().warm(cmd, dir), title, hint, false, script_matchers(problems), &crash);
    if (!doc && into->docs.empty()) remove_pane(into);  // (a split made for it, and it could not start)
    if (old) {
        Pane* p = nullptr;
        size_t at = 0;
        if (find_doc(old, &p, &at) && p == into) tab_close(at, true);  // (and its program, if it is still going)
    }
    if (doc) {
        Pane* p = nullptr;
        size_t at = 0;
        if (find_doc(doc, &p, &at) && p == into) {
            pane_ = into;
            tab_show(at);
        }
    }
    bool editing_still = false;
    for (const std::unique_ptr<Pane>& p : panes_) editing_still |= p.get() == editing;
    focus_pane(editing_still ? editing : panes_.front().get());
    if (Pane* p = nullptr; doc && task && task->keys && find_doc(doc, &p)) focus_pane(p);  // (a program typed into: menuconfig)
    return doc;
}

// The document a task's command takes "the file" from: the one in front, or,
// with a terminal in front, the first split's that shows a file (null: none).
const Doc* App::build_file_doc() const {
    const Doc* d = pane_ && pane_->doc && !pane_->doc->term ? pane_->doc : nullptr;
    for (size_t i = 0; !d && i < panes_.size(); ++i)
        if (panes_[i]->doc && !panes_[i]->doc->term) d = panes_[i]->doc;
    return d;
}

// What a task's command may name (with_vars), from that file.
TaskVars App::build_vars() const {
    TaskVars v;
    std::string host, there;
    const std::string root = buildui_ ? buildui_->builds.build_looked_root(build_root()) : build_root();
    v.workdir = split_remote(root, &host, &there) ? there : root;
    const Doc* d = build_file_doc();
    if (!d || d->ed.path.empty()) return v;
    const std::string full = is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path);
    v.file = split_remote(full, &host, &there) ? there : full;
    const Editor& ed = d->ed;
    const u64 at = ed.cursor();
    v.line = std::to_string(ed.buf.line_of(at) + 1);
    auto word = [&](u64 off) {
        char c = 0;
        return off < ed.buf.size() && ed.buf.read(off, &c, 1) == 1 && (std::isalnum(static_cast<unsigned char>(c)) || c == '_');
    };
    u64 lo = at, hi = at;
    while (lo > 0 && at - lo < 256 && word(lo - 1)) --lo;
    while (hi - at < 256 && word(hi)) ++hi;
    v.word = ed.buf.text(lo, hi - lo);
    lo = ed.sel_min(), hi = ed.sel_max();
    if (d == pane_->doc) vim_selection(&lo, &hi);  // (Vim's Visual mode's)
    if (hi > lo) v.selection = ed.buf.text(lo, std::min<u64>(hi - lo, 1u << 20));
    return v;
}

// A file at a line and column, in a split that shows text: the one with
// the keyboard, unless that is a terminal's (the build's output), then the
// first that is not. Where the cursor was is somewhere to come back to.
// A path printed that is not here, as the project's file (pathmap.hpp):
// paths.map, then what was learnt this session (a guess that worked, a
// source chosen for the debugger), then (paths.auto) a guess. "" if none.
std::string App::path_mapped(const std::string& path) {
    if (path.empty() || is_remote(path)) return {};
    const std::string* rootp = panel_root();
    const std::string root = rootp ? *rootp : default_workdir();
    if (is_remote(root)) return {};
    PathMap map = cfg_.path_map;
    map.insert(map.end(), path_learned_.begin(), path_learned_.end());
    std::string from, to;
    const std::string got = path_remap(path, root, map, cfg_.path_auto, [](const std::string& p) { return fs_kind(p) == 1; }, &from, &to);
    if (!got.empty() && !from.empty() && std::ranges::none_of(map, [&](const auto& m) { return m.first == from; })) path_learned_.emplace_back(from, to);
    return got;
}

void App::run_args_pick() {
    const BuildTask* rc = run_config();
    if (!rc) {
        // (None chosen, and the build made one program: a configuration for
        // it, chosen, then its arguments asked.)
        std::vector<std::string> progs = cmake().programs();
        if (progs.empty() && !build_program().empty()) progs.push_back(build_program());
        const std::string root = build_root();
        if (progs.size() != 1 || root.empty()) return notify(progs.empty() ? "Nothing to run yet: build the project first" : "Choose the program to run first: the Build tab's Run button lists them", 1);
        const std::string rel = progs[0].starts_with(root + "/") ? progs[0].substr(root.size() + 1) : progs[0];
        const std::string leaf = rel.substr(rel.rfind('/') + 1);
        auto json_quote = [](const std::string& v) {
            std::string o = "\"";
            for (const char c : v) o += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
            return o + "\"";
        };
        std::string why;
        if (!run_json_add(root + "/" + kRunConfigs, "{ \"name\": " + json_quote(leaf) + ", \"program\": " + json_quote(rel) + ", \"args\": [], \"cwd\": \".\" }", &why))
            return notify("Cannot add a configuration to " + std::string(kRunConfigs) + ": " + why, 1);
        build_changed();
        builds().build_when_ready([this, leaf] {
            if (run_config_choose(leaf)) run_args_pick();
        });
        return;
    }
    const std::string name = rc->name;
    std::vector<std::string> past = run_args_[name];
    if (std::ranges::find(past, rc->args) == past.end() && !rc->args.empty()) past.push_back(rc->args);  // (its own, last)
    std::vector<std::string> items = {"New arguments\xE2\x80\xA6"};
    for (const std::string& a : past) items.push_back(a.empty() ? std::string("(none)") : a);
    find_choose_item("Run " + name + " with", std::move(items), [this, name, past](int i) {
        if (i < 0) return;
        if (i > 0 && static_cast<size_t>(i) <= past.size()) return run_args_go(name, past[static_cast<size_t>(i) - 1]);
        find_choose(kFindInput, "Arguments for " + name + " (as a shell splits them)", past.empty() ? std::string() : past.front(), [this, name](const std::string& typed) { run_args_go(name, typed); });
    });
}

void App::run_args_go(const std::string& config, const std::string& args) {
    const BuildTask* rc = run_config();
    if (!rc || rc->name != config) return notify("The run configuration chosen is not " + config + " any more", 1);
    std::vector<std::string>& past = run_args_[config];
    std::erase(past, args);
    past.insert(past.begin(), args);
    if (past.size() > 12) past.resize(12);
    snap_note();  // (kept in the session)
    buildui_->builds.run_with_args(args);
    dirty_ = true;
}

void App::path_choose(const std::string& from, const std::string& to) {
    std::erase_if(path_learned_, [&](const auto& m) { return m.first == from; });
    path_learned_.insert(path_learned_.begin(), {from, to});  // (before a guess)
    path_chosen_.insert(from);
    snap_note();  // (the session written soon)
}

bool App::go_to_place(const std::string& given, u32 line, u32 col) {
    std::string path = given;
    if (!is_remote(path) && !SDL_GetPathInfo(path.c_str(), nullptr)) {  // (opening it would make a new, empty one)
        path = path_mapped(given);
        if (path.empty()) {
            notify("No file " + given + " (paths.map in Settings maps a folder printed to one here)", 1);
            return false;
        }
    }
    if (pane_->doc->term)
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->doc && !p->doc->term) {
                focus_pane(p.get());
                break;
            }
    lsp().remember_place();
    if (!open_path(path.c_str(), true)) return false;  // (another machine's: its tab goes if it is not there)
    show_place(line ? line - 1 : 0, col ? col - 1 : 0);
    return true;
}

// The file in front to begin with (a SARIF file open in a tab is one
// Enter away), else the project's folder.
void App::build_read_choose() {
    const Doc& d = *pane_->doc;
    std::string start = !d.term && !d.ed.path.empty() ? (is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path)) : build_root() + "/";
    find_choose(kFindOpen, "Read the problems from", start, [this](const std::string& path) {
        if (!path.empty()) build_read(path);
    });
}

void App::build_read(const std::string& given) { buildui_->builds.build_read(is_remote(given) ? given : full_path(given)); }

// The build's problems in the text of the split with the keyboard (the
// document in front, if it is a file's), as the language server's are.
void App::build_marks(FrameDesc& fd) {
    Doc& d = *pane_->doc;
    if (focus_view_ >= fd.view_count || d.term || d.ed.path.empty()) return buildui_->builds.build_marks(0, nullptr, {}, nullptr, 0, 0);
    const i64 right = std::llround(pane_->scroll_x) - pad_x_ + (pane_->x1 - pane_->text_x);
    const u32 edge = right > 0 ? static_cast<u32>(right / text_cw()) : 0;
    buildui_->builds.build_marks(d.id, &d.ed, is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path), &fd.views[focus_view_].grid, edge, pane_->cur_line);
}

std::string App::build_marks_dump() { return buildui_->builds.build_marks_dump(pane_->doc->id); }

int App::build_reserve(const Pane& p) const {
    if (p.y0 != 0 || p.x1 < px_w_ - 1) return 0;
    return buildui_->builds.build_reserve();
}

// (In the studio frame the toolbar has the Run button: the old one's cells are not made, and no tab bar keeps room for it.)
void App::build_measure() { buildui_->builds.build_measure(px_w_, font_ && !studio_on() ? tabs_px() : 0, start_shown()); }

void App::build_layout(int w, FrameDesc& fd) {
    if (studio_on()) return;  // (the toolbar has the Run button: appstudio.cpp)
    buildui_->builds.build_layout(w, tabs_px(), fd);
}

bool App::build_mouse_down(const SDL_MouseButtonEvent& b) { return buildui_->builds.build_mouse_down(b, static_cast<int>(b.x * density_), static_cast<int>(b.y * density_)); }

std::string App::build_label() const { return buildui_->builds.build_label(px_w_); }
std::string App::build_activity() const { return buildui_->builds.build_activity(px_w_); }

std::string App::build_progress_dump() { return buildui_->builds.build_progress_dump(px_w_); }

bool App::build_wait(u64 ms) {  // the build's program has ended, and the targets being listed, or a file being read for problems, are (60 s at most, unless asked for longer)
    const bool done = settle_until([&] { return buildui_->builds.build_idle(); }, ms);
    term_sync();
    builds().build_first_take();
    return done;
}

void App::build_first_settle() {
    if (!build_first_busy()) return;
    build_wait();
}

// ---------------------------------------------------------------- the build's own (builds.hpp)

// Whether a loose file at the top of the folder is new to its tasks: the
// folder has none of a project's, and "Run the file" does not name it.
bool App::build_loose_unlisted(const std::string& path) {
    if (!buildui_ || !builds().build_ready_for(std::string(path_dir(path)))) return false;  // (not looked at yet: it will be there)
    const std::string name(path_base(path));
    const std::vector<BuildTask> tasks = builds().build_tasks();
    return only_loose(tasks) && std::ranges::none_of(tasks, [&](const BuildTask& t) {
        return t.system == kLooseSystem && std::ranges::contains(t.choices, name, &std::pair<std::string, std::string>::first);
    });
}

void App::build_changed() {
    if (buildui_) buildui_->builds.build_changed();
}
bool App::build_waiting() const { return buildui_ && buildui_->builds.build_waiting(); }
const BuildTask* App::run_config() const { return buildui_ ? buildui_->builds.run_config() : nullptr; }
std::string App::build_chosen() const { return buildui_ ? buildui_->builds.build_chosen() : std::string(); }
bool App::build_chosen_auto() const { return !buildui_ || buildui_->builds.build_chosen_auto(); }
std::string App::build_program_seen() { return buildui_ ? buildui_->builds.build_program_seen() : std::string(); }
std::string App::build_program() { return buildui_ ? buildui_->builds.build_program() : std::string(); }
bool App::run_config_choose(const std::string& name) { return buildui_ && buildui_->builds.run_config_choose(name); }
const RunEnvironment* App::run_environment() const { return buildui_ ? buildui_->builds.run_environment() : nullptr; }

bool App::build_left(u64 doc) const { return buildui_ && buildui_->builds.build_left(doc); }
void App::build_ended(u64 doc, int status, const std::string& missing) {
    buildui_->builds.build_ended(doc, status, missing);
    cxx_tools().cache_stats_end(doc);
    testing().junit_again();  // (a run that wrote a JUnit report: its results)
    testing().after_build(doc, status);  // (a build that made test programs: their tests listed, as they list them)
    sv().run_ended(doc, status);  // (a simulation configuration's run: its log's assertions)
    bazel().built(build_run_command(doc), status);  // (its compile database, where it could not be made before)
    spack().built(build_run_command(doc));  // (what it installed, for what starts next)
    pio().programs_forget();      // (pioasm's headers it may have made: the PIO tab's programs found again)
    // (A command's run that something waits for: told how it ended.)
    run_told(doc, status);
}
void App::run_told(u64 doc, int status) {
    if (const auto it = ended_then_.find(doc); it != ended_then_.end()) {
        const std::function<void(int)> then = std::move(it->second);
        ended_then_.erase(it);
        then(status);
    }
}
// Whoever waits for its end is told on the loop's next turn, its tab gone by
// then (they open tabs, and run what comes next).
void App::run_closed(u64 doc) {
    main_.post([this, doc] {
        testing().closed(doc);
        sv().run_ended(doc, TaskRunner::kClosed);
        run_told(doc, TaskRunner::kClosed);
    });
}
std::string App::build_run_command(u64 doc) const { return buildui_ ? buildui_->builds.run_command(doc) : std::string(); }
void App::build_forget(u64 doc) {
    if (buildui_) buildui_->builds.build_forget(doc);
}
bool App::build_first_busy() const { return buildui_ && buildui_->builds.build_first_busy(); }
int App::build_wait_ms() const { return buildui_ ? buildui_->builds.build_wait_ms() : -1; }
void App::build_found(u64 doc, std::vector<BuildProblem> found) {
    hdl().hdl_problems_original(&found);  // (those in Verilog that other sources made: at the lines they came from, apphdlgen.cpp)
    literate().problems(&found);  // (those in files written out of a note: said of the note)
    const u32 hidden = fpga_msgs().hide(&found);  // (those the project's rules hide: appfpgamsg.cpp)
    buildui_->builds.build_found(doc, std::move(found));
    buildui_->builds.build_hidden(doc, hidden);
}
void App::build_outcome(u64 doc, std::vector<BuildScan::TestResult> results, const BuildScan::Outcome* outcome) {
    testing().stressed(doc, &results);  // (a test run many times at once: how far it is)
    testing().live(doc, results);  // (the Tests tab's run's: each as it ends)
    buildui_->builds.build_outcome(doc, std::move(results), outcome);
}
std::string App::build_wait_left() const { return buildui_ ? buildui_->builds.build_wait_left() : "nothing"; }
bool App::build_live() const { return buildui_ && buildui_->builds.build_live(); }
bool App::build_busy() const { return buildui_ && buildui_->builds.build_busy(); }

// A task or run configuration from another tool's files (.vscode's): run
// only in a trusted folder; one not trusted yet asks, what it would run
// shown, and is remembered (trust.hpp).
bool App::trusted_for(const std::string& root, const BuildTask& t) {
    if (!t.foreign || folder_trusted(root)) return true;
    const std::string what = t.config ? (t.program + (t.args.empty() ? "" : " " + t.args)) : t.cmd;
    const bool vscode = t.system == "VS Code";
    const std::string from = t.kind == "script" ? " is a script of this folder's, and you have not trusted the folder yet. It runs:\n\n"
                             : vscode           ? " is from .vscode, another editor's files in this folder, not yours. It runs:\n\n"
                                                : " is " + (t.kind == "own" ? t.system : std::string("from this folder's .blit")) + ", and you have not trusted the folder yet. It runs:\n\n";
    const std::string top = trust_top(root);  // (what is trusted: the whole of its work tree)
    const std::string asked = "Trust " + (top == trust_key(root) ? root : top) + "?\n\n" + t.name + from + what + "\n\n" + trust_lets(root);
    if (!confirm(asked, "Trust and run", "Cancel", false)) return false;
    trust_folder(root);
    return true;
}

// What a box cannot show whole is not trusted from it.
bool App::trusted_to_run(const std::string& root, const std::string& name, const std::string& what, const std::string& whose) {
    if (!folder_held_back(root)) return true;
    if (!trust_box_shows(what)) {
        notify(name + " is " + (whose.empty() ? "from this folder's .blit" : whose) + ", and what it runs is more than a box can show: read it there, then \"Trust this folder\" lets it run", 1);
        return false;
    }
    BuildTask t;
    t.name = name, t.cmd = what, t.foreign = true;
    if (!whose.empty()) t.kind = "own", t.system = whose;
    return trusted_for(root, t);
}

BLIT_COMMANDS(Build, 1200) {
    cmds.own("Build with profile-guided optimization (PGO, BOLT)", {}, [this] { builds().build_when_ready([this] { pgo().run(); }); });  // (the folder's run configurations read first)
#if BLIT_DEV  // (appbenchres.cpp: Debug builds only)
    cmds.own("Keep the benchmark results\xE2\x80\xA6", {}, [this] { variants().bench_keep(); }).dev = true;
#endif
#if BLIT_DEV  // (appbenchres.cpp: Debug builds only)
    cmds.own("Compare benchmark results\xE2\x80\xA6", {}, [this] { variants().bench_compare_pick(); }).dev = true;
#endif
    cmds.own("Wrap the lines in variants", {}, [this] { variants().wrap_lines(); });
    cmds.own("Switch the variant\xE2\x80\xA6", {}, [this] { variants().switch_pick(); });
    cmds.own("Where did this file come from?", {}, [this] { variants().prov_where(); });
    finished_runs().maker("sweep", {.again = [this](const FeedRun& r) {
        if (const std::string why = sweep_again(assembly(), r); !why.empty()) notify(why, 1);
    }});
    finished_runs().maker("clean", {.again = [this](const FeedRun& r) {
        if (!builds().run_clean_again(r.name)) notify("No task is called " + r.name.substr(0, r.name.rfind(" (")) + " now: it cannot be run again in a clean environment", 1);
    }});
    cmds.own("Show the recent runs", {}, [this] {
        panel_show_named("Runs");
        runs().refresh();
    });
    cmds.own("Filter the recent runs\xE2\x80\xA6", {}, [this] {
        panel_show_named("Runs");
        runs().refresh();
        runs().filter_ask();
    });
    cmds.own("Clean up the files of finished runs\xE2\x80\xA6", {}, [this] { runs().clean_pick(); });
    cmds.own("What changed since the last commit", {}, [this] { runs().digest(); });
    cmds.own("What changed since a commit\xE2\x80\xA6", {}, [this] { runs().digest_pick(); });
    cmds.own("Run the chosen task", {key(SDLK_B, kP | kS)}, [this] { builds().build_run(-1); });
    cmds.renamed("Run the build task", "Run the chosen task");  // (it runs a run configuration too, once one is chosen)
    cmds.own("Build the project", {}, [this] { builds().build_default(); });
    cmds.own("Build the target of the file in front", {}, [this] { builds().build_of_file(); });
    cmds.own("Run with arguments\xE2\x80\xA6", {}, [this] { run_args_pick(); });
    cmds.own("Stop the build", {key(SDLK_PERIOD, kP)}, [this] { builds().build_stop(); });
    cmds.own("Stop a running task\xE2\x80\xA6", {}, [this] { builds().build_stop_pick(); });
    cmds.own("Rerun a task when files change\xE2\x80\xA6", {}, [this] { builds().build_watch_pick(); });
    cmds.own("Stop rerunning a task when files change\xE2\x80\xA6", {}, [this] { builds().build_watch_end_pick(); });
    cmds.own("Build in a clean environment", {}, [this] { builds().build_clean(); });
    cmds.own("Run a task in a clean environment\xE2\x80\xA6", {}, [this] { builds().build_clean_pick(); });
    cmds.tab("Show Build", {key(SDLK_U, kP | kS)}, Commands::kBuild);
    cmds.own("Look for build systems again", {}, [this] { build_changed(); });
    cmds.own("Edit the run configurations", {}, [this] { builds().run_config_edit(); });
    cmds.own("Read the problems from this file\xE2\x80\xA6", {}, [this] { build_read_choose(); });
}

// The side panel's Build tab: the build systems and tasks, and the last run.
void App::panel_show_build() { panel_show_named("Build"); }

BLIT_PANEL(Build, 600) {
    tab.icon = 0xF0AD;  // (a wrench)
    tab.mark = "B";
    tab.gen = [this] { return std::array<u64, 2>{build_counts_.gen, 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return builds().build_panel_key(k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        builds().build_panel_click(row, col, b);
        return true;
    };
    tab.draw = [this](PanelDraw& d) { builds().build_panel_draw(d.box, d.focus); };
}

// The side panel's Runs tab: the Recent Runs feed (appruns.cpp).
BLIT_PANEL(Runs, 900) {
    tab.icon = 0xF1DA;  // (a clock turning back: history)
    tab.mark = "R";
    tab.shown = [this] { runs().refresh(); };
    tab.gen = [this] { return std::array<u64, 2>{runs().gen(), 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return runs().panel_key(k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        runs().panel_click(row, col, b);
        return true;
    };
    tab.draw = [this](PanelDraw& d) { runs().panel_draw(d.box, d.focus, d.ui_names, d.name_at); };
}

}  // namespace blit

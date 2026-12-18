// Debugging in the app (debugger.hpp has the debugger's state and logic):
// its tabs (the fault report, the disassembly, memory, the debug console:
// made, brought to the front, their text put in), the program's terminal,
// a file shown at a line, the gutter clicked, the line it stopped on and
// the values drawn in the views, and the rest of blit lent to it (Host).
// A feature of its own (appdebug.hpp), through AppCore.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <optional>

#include <unistd.h>

#include "appdebug.hpp"
#include "apppython.hpp"
#include "gpukit.hpp"
#include "rtt.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "cmakeproj.hpp"
#include "config.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "highlight.hpp"
#include "hungstacks.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "svd.hpp"
#include "tabletabs.hpp"
#include "trust.hpp"

namespace blit {

struct DebugFeature::Host final : Debugger::Host {
    DebugFeature& f;
    AppCore& core;
    Debugger dbg;

    Host(DebugFeature& feature, AppCore& c) : f(feature), core(c), dbg(*this, c.debug_gen()) {}

    TabLooks looks() override { return core.tab_looks(); }
    void redraw() override { core.redraw(); }
    bool modal() override { return core.config().modal; }
    bool vim_normal_idle() override { return core.vim_idle(); }
    bool inline_values() override { return core.config().debug_inline_values; }
    bool debuginfod() override { return core.config().debug_debuginfod; }
    void notify(const std::string& text, int level) override { core.notify(text, level); }
    void ask(Ask what, const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answer) override {
        if (what == kFolder) return core.ask_folder(prompt, typed, std::move(answer));
        if (what == kText) return core.ask(prompt, typed, std::move(answer));
        core.ask_file(prompt, typed, std::move(answer));
        if (what == kNewFile) core.ask_any_name();
    }
    void choose_item(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chose) override { core.choose(prompt, std::move(items), std::move(chose)); }
    void find_on_tab(std::function<void(const std::string&)> tab) override { core.find_on_tab(std::move(tab)); }
    std::string find_typed() override { return core.find_typed_text(); }
    void find_set_typed(const std::string& text) override { core.find_set_typed(text); }
    std::string chord_text(SDL_Keycode key, SDL_Keymod mod) override { return core.chord_text(static_cast<u32>(key), static_cast<u16>(mod)); }
    std::string folder() override { return core.panel_root_dir(); }
    std::string build_root() override { return core.build_root(); }
    std::string default_workdir() override { return core.default_workdir(); }
    int panel_px() override { return core.panel_px(); }
    int panel_tab() override { return static_cast<int>(core.panel_tab()); }
    bool panel_has_keyboard() override { return core.panel_has_keyboard(); }
    void panel_toggle() override { core.panel_toggle(); }
    void panel_show_debug() override { core.panel_show_debug(); }
    void panel_focus(bool on) override { core.panel_focus(on); }
    Debugger::Front front() override {
        Doc& d = *core.front_doc();
        return {d.id, &d.ed, !d.ed.path.empty() && d.has_own_text(), d.loading};
    }
    Editor* editor_of(u64 doc) override {
        Doc* d = core.find_doc(doc);
        return d ? &d->ed : nullptr;
    }
    void each_doc(const std::function<void(u64, Editor&)>& fn) override {
        core.each_tab([&](Doc& d, bool) { fn(d.id, d.ed); });
    }
    bool open_path(const std::string& path) override { return core.open_file(path); }
    void show_value_table(const std::string& expr) override { f.value_table(expr); }
    void clip_set(const std::string& text) override { core.clip_set(text); }
    void job(std::function<std::function<void()>(std::stop_token)> work) override { core.job(std::move(work)); }
    std::string source_mapped(const std::string& path) override { return core.path_mapped(path); }
    std::vector<std::pair<std::string, std::string>> source_maps() override {
        // (paths.map's, whole: a folder given from the project's made so; then those learnt.)
        std::vector<std::pair<std::string, std::string>> out;
        const std::string root = folder();
        for (const auto& [from, to] : core.config().path_map)
            if (from.starts_with('/')) out.emplace_back(from, to.starts_with('/') ? to : to == "." || to.empty() ? root : root + "/" + to);
        for (const auto& m : core.paths_learned())
            if (m.first.starts_with('/') && std::ranges::none_of(out, [&](const auto& o) { return o.first == m.first; })) out.push_back(m);
        return out;
    }
    void source_chosen(const std::string& from, const std::string& to) override { core.path_choose(from, to); }
    void scroll_to_cursor() override { core.cursor_shown(); }
    void tab(u64& id, const char* title, bool no_numbers) override {
        if (Doc* d = core.view_open(&id, title)) d->no_numbers = no_numbers;  // (the debugger's own say: a listing keeps its numbers)
    }
    void tab_fill(u64 doc, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col, bool errors) override {
        Doc* d = core.find_doc(doc);
        if (!d) return;
        if (errors) d->style_bits[2] = kInkDiagnostic << kCellInkShift;
        core.view_fill(doc, std::move(text), std::move(off), std::move(style), line, col);
    }
    u32 tab_width(u64 doc) override { return core.tab_wrap_width(doc); }
    void console_line(u64 doc, u64 start, const std::string& input, size_t at) override {
        Doc* d = core.find_doc(doc);
        if (!d) return;
        Editor& ed = d->ed;
        ed.replace(start, ed.buf.size(), input);
        ed.mark_saved();
        if (d->marks) d->marks->end = ed.buf.size();  // (what is typed is plain: no run of its own to move)
        ed.move_to(start + at, false);
        core.tab_cursor_shown(doc);
        core.redraw();
    }
    void open_at(const std::string& path, u64 line, bool beside, bool when_read) override { core.debug_open_at(path, line, beside, when_read, dbg.debug_console_back()); }
    u64 terminal(const std::string& dir, const std::string& command, const std::string& title) override { return core.term_docked(dir, command, title); }
    void terminal_ended(u64 doc, std::function<void(int)> fn) override { core.term_ended(doc, std::move(fn)); }
    void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> fn) override { core.notify_act(text, level, action, std::move(fn)); }
    void console(bool toggle) override { f.console(toggle); }
    i64 term_pid(u64 doc) override { return core.term_pid(doc); }
    std::string term_tty(u64 doc) override { return core.term_tty(doc); }
    const BuildTask* run_config() override { return core.run_config(); }
    std::string build_program() override { return core.build_program(); }
    std::vector<std::string> build_programs() override { return core.build_programs(); }
    const BuildTask* board_config() override { return core.board_config(); }
    void build_first(const std::string& what, std::function<void()> go, const BuildTask* config) override { core.build_first(what, std::move(go), config); }
    bool build_first_busy() override { return core.build_first_busy(); }
    void build_first_settle() override { core.build_first_settle(); }
    bool build_ready_for(const std::string& root) override { return core.build_ready_for(root); }
    void build_when_ready(std::function<void()> go) override { core.build_when_ready(std::move(go)); }
    void flash_board(std::function<void(bool)> then) override { core.flash_board(std::move(then)); }
    bool flash_busy() override { return core.flash_busy(); }
    void flash_forget() override { core.flash_forget(); }
    void probe_choose() override { core.probe_choose({}); }
    BoardStreams rtt_streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone) override { return core.rtt_streams(c, elf, preset, standalone); }
    void rtt_session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan) override { core.rtt_session(c, elf, attach, plan); }
    bool rtt_session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, std::function<void()> go) override { return core.rtt_session_ready(c, elf, preset, std::move(go)); }
    std::string py_adapter(const std::string& dir, std::string* python) override { return core.py_adapter(dir, python); }
    bool py_debug_ready(const std::string& dir, std::function<void()> then) override { return core.py_debug_ready(dir, std::move(then)); }
    std::string py_debugpy_why(const std::string& remote) override { return core.py_debugpy_why(remote); }
    std::string python_exe(const std::string& root) override {
        const std::optional<PyFound> py = core.python_known(root);
        return py && !py->exe.empty() && py->from != "uv" ? py->exe : std::string();
    }
    std::vector<std::string> pytest_args() override { return command_words(core.config().python_pytest_args); }
    std::string python_named(const std::string& python, const std::string& root) override { return core.python_named(python, root); }
    bool ran_there(const std::string& dir) override { return core.ran_there(dir); }
    void board_stopped(bool stopped) override { core.board_stopped_tell(stopped); }
    void plot_show(const std::string& path) override { core.show_waves(path, false, false); }
    void plot_changed(const std::string& path) override { core.waves_changed(path); }
    void unnotify_starting(const std::string& start) override { core.unnotify_starting(start); }
    // (On the jobs' workers; what comes back is run only while the debugger is.)
    void background(std::function<std::function<void()>(std::stop_token)> job) override {
        std::weak_ptr<Host> ui = f.ui_;
        core.job([job = std::move(job), ui](std::stop_token stop) -> std::function<void()> {
            std::function<void()> then = job(stop);
            if (!then) return {};
            return [then = std::move(then), ui] {
                if (ui.lock()) then();
            };
        });
    }
    bool run_config_choose(const std::string& name) override { return core.run_config_choose(name); }
};

DebugFeature::DebugFeature(AppCore& core) : core_(core) {}
DebugFeature::~DebugFeature() = default;

void DebugFeature::create() { ui_ = std::make_shared<Host>(*this, core_); }
void DebugFeature::gone() { ui_.reset(); }

// A click in that cell sets a breakpoint on its line, or takes it away. A
// test's mark there runs the test and a fold's opens it, as before (where
// a breakpoint is drawn in their place, the click is the breakpoint's).
bool DebugFeature::gutter_click(const SDL_MouseButtonEvent& b) {
    if (!ui_ || b.button != SDL_BUTTON_LEFT || !core_.gutter_shown()) return false;
    Doc& d = *core_.front_doc();
    const bool disasm = ui_->dbg.debug_disasm_doc() && d.id == ui_->dbg.debug_disasm_doc();
    if (!disasm && (d.ed.path.empty() || d.drawn_over() || d.loading)) return false;
    u64 line = 0;
    if (!core_.gutter_line(b.x, b.y, &line) || line >= d.ed.buf.line_count()) return false;
    if (!gutter(d, line)) {
        if (core_.test_gutter(d, line)) return false;
        if (core_.fold_header(line)) return false;
    }
    // (With Alt, a breakpoint there disabled or enabled again.)
    if (!disasm && (SDL_GetModState() & SDL_KMOD_ALT) && std::ranges::contains(break_lines(d), line)) return dbg().debug_enable_break(static_cast<i64>(line)), true;
    dbg().debug_toggle_break(static_cast<i64>(line));
    return true;
}
// The debug console's tab, the keyboard on it: in the terminals' split
// (made, or brought back as it was, as for a terminal) unless it was moved
// elsewhere. From there (toggle), the keyboard goes back to the split it
// came from.
void DebugFeature::console(bool toggle) {
    Host& u = *ui_;
    Doc* const front = core_.front_doc();
    if (toggle && front && console_doc(*front) && !core_.panel_has_keyboard() && !core_.find_open()) {
        core_.split_focus_id(u.dbg.debug_console_back());
        core_.redraw();
        return;
    }
    const u64 from = core_.front_split_id();
    u64 con = u.dbg.debug_console_tab();
    const u64 was = con;
    core_.dock_tab(&con, "Debug console");  // (made, or brought back with the terminals' split, as for a terminal)
    if (con != was) u.dbg.debug_console_made(con, 0);
    if (core_.front_split_id() != from) u.dbg.debug_console_made(0, from);
    u.dbg.debug_console_typing();
    dbg().debug_console_fill(true);
    core_.redraw();
}
// The line it stopped on and the values, in each view.
void DebugFeature::marks(FrameDesc& fd) {
    if (!ui_) return;
    Debugger::View views[kMaxViews];
    const u32 n = std::min<u32>(fd.view_count, kMaxViews);
    for (u32 vi = 0; vi < n; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        if (Doc* d = core_.find_doc(g.doc)) views[vi] = {d->id, &d->ed, &d->syntax, &g};
    }
    ui_->dbg.debug_marks({views, n});
}

void DebugFeature::wait(const std::string& state) {
    core_.build_first_settle();  // (what F5 builds first, and the session after it)
    // (F5 on a board: its flash, then the session.)
    core_.settle_until([&] { return !(ui_->dbg.debug_board_waiting() && (core_.flash_busy() || core_.build_first_busy())); }, 120'000);
    core_.settle_until([&] { return ui_->dbg.debug_settled(state); }, 20'000);
    // (And every request then made answered: the variables' values.)
    core_.settle_until([&] { return ui_->dbg.debug_answered(); }, 2'000);
}

u32 DebugFeature::gutter(const Doc& d, u64 line) { return ui_ ? ui_->dbg.debug_gutter(d.id, const_cast<Editor&>(d.ed), line) : 0; }
std::vector<u64> DebugFeature::break_lines(const Doc& d) { return ui_ ? ui_->dbg.debug_break_lines(d.id, d.ed) : std::vector<u64>{}; }
bool DebugFeature::console_doc(const Doc& d) const { return ui_ && ui_->dbg.debug_console_doc(d.id); }
bool DebugFeature::board_ending() const { return ui_ && ui_->dbg.debug_board_ending(); }
void DebugFeature::board_free(std::function<void()> then) {
    if (!ui_) return then();
    ui_->dbg.debug_board_free(std::move(then));
}
bool DebugFeature::board_holding(const std::string& what, bool again, std::function<void()> go) {
    if (!ui_) return false;
    const std::string name = ui_->dbg.debug_board_name();
    if (name.empty()) {
        if (!board_ending()) return false;
        board_free(std::move(go));  // (the last session still letting go of it)
        return true;
    }
    // (Its gdb server has the probe: the tool would say it is busy, or with
    // ST's shared ST-LINK server, write under the session.)
    core_.choose("Debugging " + name + " holds the probe", {"Don't", "Stop debugging, " + what + (again ? ", then debug again" : "")}, [this, again, go](int i) {
        if (i != 1) return;
        dbg().debug_end();
        if (again) return dbg().debug_board(false);  // (built, flashed, debugged: once the probe is let go of)
        board_free(go);
    });
    return true;
}
std::string DebugFeature::target() const { return ui_->dbg.debug_target(); }

// ---------------------------------------------------------------- the debugger's own (debugger.hpp)

u64 DebugFeature::stops() const { return ui_ ? ui_->dbg.debug_stops() : 0; }
bool DebugFeature::stopped() const { return ui_ && ui_->dbg.debug_stopped(); }
std::vector<u32> DebugFeature::temp_lines(const std::string& path) const { return ui_ ? ui_->dbg.debug_temp_lines(path) : std::vector<u32>{}; }
bool DebugFeature::stop_place(std::string* path, u32* line) const { return ui_ && ui_->dbg.debug_stop_place(path, line); }
void DebugFeature::session_take(const std::vector<std::string>& lines) {
    if (ui_) ui_->dbg.debug_session_take(lines);
}
void DebugFeature::start() {
    // (Another tool's launch configuration: debugged only in a trusted folder.)
    if (const BuildTask* c = core_.run_config(); c && c->foreign && !dbg().debug_running() && !core_.trusted_for(core_.build_root(), *c)) return;
    // (The folder's .gdbinit or .lldbinit, in a folder not trusted: asked,
    // what it gives the debugger shown; Not now debugs without it, trust.hpp.)
    if (const std::string root = core_.panel_root_dir(); !root.empty() && !is_remote(root) && !dbg().debug_running() && folder_held_back(root))
        for (const char* f : {".gdbinit", ".lldbinit"}) {
            std::string text;
            if (!fs_read(root + "/" + f, &text, 2048)) continue;
            const std::string asked = "Trust " + root + "?\n\nIts " + f + " gives the debugger these commands, which can run any program as you:\n\n" + text +
                                      "\n\nTrusting the folder lets them, and its other files, run, now and from now on. Not now debugs without them.";
            if (core_.confirm(asked, "Trust and debug", "Not now", false)) core_.trust_folder(root);
            break;
        }
    // F5 in a Python file with breakpoints that the run configuration does
    // not run (a module's, another file's): which, asked, not the
    // configuration's taken without a word while the breakpoints never stop.
    Doc* const front = core_.front_doc();
    if (const BuildTask* c = core_.run_config(); c && !dbg().debug_running() && front && front->ed.path.ends_with(".py") && !break_lines(*front).empty()) {
        const std::string path = full_path(front->ed.path);
        const bool python = c->program.starts_with("-m ") || c->program.ends_with(".py");
        if (python && c->program != path) {
            const std::string name = path.substr(path.find_last_of('/') + 1);
            core_.choose("Debug", {"This file, " + name, "The run configuration " + c->name}, [this, path](int i) {
                if (i == 0) {
                    dbg().debug_take_once(path, "", parent_of(path), {});
                    ui_->dbg.debug_start();
                } else if (i == 1) {
                    ui_->dbg.debug_start();
                }
            });
            return;
        }
    }
    ui_->dbg.debug_start();
}
bool DebugFeature::board_stopped(const json::Value& body) { return ui_->dbg.debug_board_stopped(body); }
void DebugFeature::periph_open() {
    ui_->dbg.debug_periph_open();
    // (No SVD for the chip: its core's registers alone. The chip's pack has
    // its SVD, a button away, rather than a command to know of.)
    if (const Svd* s = svd_now(); s && s->device.starts_with("Cortex-M core (no SVD"))
        core_.notify_act("Only the core's registers: there is no SVD for this chip yet. Its CMSIS pack has one", 0, "Find the pack", [this] { core_.packs_find(); });
}
bool DebugFeature::periph_key(const SDL_KeyboardEvent& k) {
    if (!ui_->dbg.debug_periph_key(k)) return false;
    core_.term_drop_text();  // (a key's text, h, r, p or /, is not typed after it)
    return true;
}
bool DebugFeature::board_stopped() { return ui_ && ui_->dbg.debug_board_stopped(); }
std::string DebugFeature::fault_title() { return ui_ ? ui_->dbg.debug_fault_title() : std::string(); }
const Svd* DebugFeature::svd_now() { return ui_ && ui_->dbg.debug_board_stopped() ? ui_->dbg.debug_svd() : nullptr; }
bool DebugFeature::live_key(const SDL_KeyboardEvent& k) {
    if (!ui_->dbg.debug_live_key(k) && !ui_->dbg.debug_signals_key(k)) return false;  // (the live watch's, the signals tab's)
    core_.term_drop_text();
    return true;
}
std::string DebugFeature::agent_json(std::string_view what) {
    if (!ui_) return R"({"ok":true,"state":"idle","note":"no debug session"})";
    return ui_->dbg.agent_json(what);
}
void DebugFeature::probe_here() {
    const Editor& ed = core_.front_doc()->ed;
    std::string e;
    if (ed.has_selection()) {
        e = ed.buf.text(ed.sel_min(), std::min<u64>(ed.sel_max() - ed.sel_min(), 200));
    } else {  // (the name the cursor is in, a member's path with it: cfg.rate, p->len)
        const u64 line = ed.buf.line_of(ed.cursor()), start = ed.buf.line_start(line);
        const std::string text = ed.buf.text(start, ed.line_end(line) - start);
        const size_t at = static_cast<size_t>(ed.cursor() - start);
        const auto word = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; };
        size_t a = std::min(at, text.size()), b = a;
        for (;;) {
            if (a > 0 && (word(text[a - 1]) || text[a - 1] == '.')) --a;
            else if (a > 1 && text.compare(a - 2, 2, "->") == 0) a -= 2;
            else break;
        }
        while (b < text.size() && word(text[b])) ++b;
        while (a < b && !word(text[a]) ) ++a;
        e = text.substr(a, b - a);
    }
    ui_->dbg.debug_probe(e);
}
std::vector<DebugProbeNote> DebugFeature::probe_notes(u32 vi) const { return ui_ ? ui_->dbg.debug_probe_notes(vi) : std::vector<DebugProbeNote>{}; }
// "Debug the CMake configure": the active build folder's (else build/) configured under CMake's debugger.
void DebugFeature::cmake_configure() {
    const std::string root = core_.build_root();
    if (root.empty() || fs_kind(root + "/CMakeLists.txt") != 1) return core_.notify("Debugging the configure is CMake's: open a folder with a CMakeLists.txt", 1);
    std::string build = cmake_active_build(root);
    if (build.empty()) build = root + "/build";
    ui_->dbg.debug_cmake(root, build);
}
void DebugFeature::target(std::string* program, std::string* args, std::string* cwd) const {
    if (ui_) ui_->dbg.debug_target(program, args, cwd);
}

// "Show the array at the cursor as a picture": paused under debugpy, the
// array saved by the program itself in the frame chosen (Debugger::
// debug_picture); else a notebook's kernel's (nb_value_at_cursor). It opens
// in the inspector (inspect.hpp).
void DebugFeature::array_picture() {
    if (!ui_ || !ui_->dbg.debug_python_paused())
        return core_.front_doc()->nb ? core_.nb_value_at_cursor(true) : core_.notify("Not a notebook, and no Python program paused in the debugger", 1);
    const std::string expr = core_.nb_expr_at_cursor();
    if (expr.empty()) return core_.notify("No name at the cursor", 1);
    core_.notify("Working out " + expr + "\xE2\x80\xA6");
    ui_->dbg.debug_picture(expr, [this, expr](const std::string& path, const std::string& why) {
        core_.unnotify("Working out " + expr + "\xE2\x80\xA6");
        if (path.empty()) return core_.notify(expr + ": " + why, 1);
        if (!core_.open_file(path)) return;
        core_.front_doc()->title = "Picture: " + expr;
        core_.redraw();
    });
}
// A paused Python program's value (an expression in the frame shown) as a
// table: written as CSV by the program, opened in the table view.
void DebugFeature::value_table(const std::string& expr, bool plot) {
    if (!ui_ || !ui_->dbg.debug_python_paused()) return core_.notify("No Python program paused in the debugger", 1);
    core_.notify("Working out " + expr + "\xE2\x80\xA6");
    ui_->dbg.debug_table(expr, [this, expr, plot](const std::string& path, const std::string& why) {
        core_.unnotify("Working out " + expr + "\xE2\x80\xA6");
        if (path.empty()) return core_.notify(expr + ": " + why, 1);
        if (!core_.open_file(path)) return;
        Doc& d = *core_.front_doc();
        d.title = "Value: " + expr;
        // (Plotted: its first column of values, against its index, as p in the table would.)
        if (plot && d.table) TableTabs::plot_when_read(*d.table, -1, {1});
        core_.redraw();
    });
}

// "Plot the array at the cursor": a paused Python program's vector (or a
// list, a Series) as a table, its values plotted under it.
void DebugFeature::value_plot() {
    if (!ui_ || !ui_->dbg.debug_python_paused()) return core_.notify("No Python program paused in the debugger", 1);
    const std::string expr = core_.nb_expr_at_cursor();
    if (expr.empty()) return core_.notify("No name at the cursor", 1);
    value_table(expr, true);
}

// "Show the value at the cursor": a paused Python program's (as a table),
// else a notebook's kernel's.
void DebugFeature::value_at_cursor() {
    if (ui_ && ui_->dbg.debug_python_paused() && !core_.front_doc()->nb) {
        const std::string expr = core_.nb_expr_at_cursor();
        if (expr.empty()) return core_.notify("No name at the cursor", 1);
        return value_table(expr);
    }
    core_.nb_value_at_cursor(false);
}

Debugger& DebugFeature::dbg() const { return ui_->dbg; }

// ---------------------------------------------------------------- a bundle to share

// "Save the debug state as a bundle to share…": a .tar.gz of what someone
// else needs to see where a debugging session is: the breakpoints and
// watches, the Debug tab as it is (threads, the stack, the variables, the
// watches' values), the session's state, the task and run configuration
// built and debugged (and the project's run configurations and presets),
// and the last lines of the debug console, the last run's output and
// blit's messages. Written beside the project unless another name is typed.
void DebugFeature::bundle() {
    const std::string root = core_.build_root();
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    const std::string name = std::string("blit-debug-") + stamp;
    const std::string where = is_remote(root) || root.empty() ? std::string(SDL_getenv("HOME") ? SDL_getenv("HOME") : "/tmp") : root;
    core_.ask("Save the debug state as", where + "/" + name + ".tar.gz", [this, root, name](const std::string& typed) {
        if (typed.empty()) return;
        std::string dest = typed;
        if (dest.starts_with("~/") && SDL_getenv("HOME")) dest = std::string(SDL_getenv("HOME")) + dest.substr(1);
        if (is_remote(dest)) return core_.notify("The bundle is written on this machine: name a file here", 1);
        auto tail = [](const std::string& text, size_t lines) {
            size_t at = text.size(), n = 0;
            while (at > 0 && n <= lines)
                if (text[--at] == '\n') ++n;
            return n > lines ? text.substr(at + 1) : text;
        };
        std::vector<std::pair<std::string, std::string>> files;
        std::string readme = "A debugging session's state, saved by blit to be shared.\n\nProject: " + root + "\nTask: " + core_.build_chosen() + "\n";
        if (ui_) {
            readme += "Session: " + dbg().debug_dump() + "\n";
            files.push_back({"debug-tab.txt", ui_->dbg.debug_rows_text()});
        }
        // (blit's own record of them, with each breakpoint written as a
        // person reads it: the file and its line counted from 1.)
        std::string marks;
        const std::string kept = dbg().debug_session_text();
        for (std::string_view rest = kept; !rest.empty();) {
            const size_t nl = rest.find('\n');
            const std::string_view line = rest.substr(0, nl);
            rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
            std::vector<std::string_view> f;
            for (size_t at = 0;;) {
                const size_t tab = line.find('\t', at);
                f.push_back(line.substr(at, tab == std::string_view::npos ? std::string_view::npos : tab - at));
                if (tab == std::string_view::npos) break;
                at = tab + 1;
            }
            if ((f[0] == "break" || f[0] == "breakoff") && f.size() >= 6) {
                marks += "breakpoint " + std::string(f[5]) + ":" + std::to_string(std::atoll(std::string(f[1]).c_str()) + 1) + (f[0] == "breakoff" ? " (off)" : "");
                if (!f[2].empty()) marks += " if " + std::string(f[2]);
                if (!f[3].empty()) marks += " hits " + std::string(f[3]);
                if (!f[4].empty()) marks += " logs " + std::string(f[4]);
                marks += "\n";
            } else {
                marks += std::string(line) + "\n";
            }
        }
        files.push_back({"breakpoints-and-watches.txt", marks});
        // The task and run configuration (this machine's files only: one on
        // another machine is not read from the main thread).
        std::string build = "Task: " + core_.build_chosen() + "\n";
        if (!is_remote(root))
            for (const char* f : {kRunConfigs, "CMakePresets.json", "CMakeUserPresets.json", ".vscode/launch.json"}) {
                std::string text;
                if (fs_read(root + "/" + f, &text)) files.push_back({std::string("project/") + f, text});
            }
        files.push_back({"build.txt", build});
        files.push_back({"last-run-output.txt", tail(core_.build_dump_text(), 400)});
        core_.each_tab([&](Doc& d, bool) {
            if (console_doc(d)) files.push_back({"debug-console.txt", tail(d.ed.buf.text(0, d.ed.buf.size()), 400)});
        });
        if (const std::vector<std::string>* all = core_.messages_kept()) {
            std::string m;
            for (size_t i = all->size() > 200 ? all->size() - 200 : 0; i < all->size(); ++i) m += (*all)[i] + "\n";
            files.push_back({"messages.txt", m});
        }
        files.insert(files.begin(), {"README.txt", readme});
        // Written into a folder of the cache, packed by tar, the folder then removed.
        const std::string tmp = cache_dir() + "/bundle-" + std::to_string(::getpid()) + "-" + std::to_string(SDL_GetTicks());
        std::string err;
        for (const auto& [file, text] : files)
            if (!fs_mkdirs(parent_of(tmp + "/" + name + "/" + file), &err) || !fs_write(tmp + "/" + name + "/" + file, text, &err)) {
                std::error_code ec;
                std::filesystem::remove_all(tmp, ec);
                return core_.notify("Cannot write the bundle: " + err, 1);
            }
        const size_t count = files.size();
        core_.script_run({"tar", "-czf", dest, "-C", tmp, name}, {}, [this, tmp, dest, count](int code, const std::string&, const std::string& e) {
            std::error_code ec;
            std::filesystem::remove_all(tmp, ec);
            if (code != 0) return core_.notify("tar could not write " + dest + (e.empty() ? "" : ": " + e.substr(0, e.find('\n'))), 1);
            core_.notify("Saved the debug state in " + dest + " (" + std::to_string(count) + " files)");
        });
    });
}

// "Show the threads by stack and their locks" (hungstacks.hpp): the paused
// program's threads grouped by the stacks they share, each one waiting for
// a mutex and the thread holding it, a cycle of them a deadlock.
void DebugFeature::threads_show() {
    if (!ui_->dbg.debug_stopped()) return core_.notify("The threads by stack: a program paused in the debugger (pause it where it hangs)", 1);
    ui_->dbg.debug_all_threads([this](std::vector<HungThread> threads, const std::string& why) {
        if (!why.empty()) return core_.notify("The threads: " + why, 1);
        core_.open_page("Threads", hung_markdown(threads, core_.build_root()));
        const auto cycles = hung_cycles(threads);
        size_t waiting = 0;
        for (const HungThread& t : threads) waiting += hung_waits(t.frames);
        if (!cycles.empty()) return core_.notify("Deadlock: " + std::to_string(cycles.front().size()) + " threads wait for mutexes each other holds", 1);
        core_.notify(std::to_string(threads.size()) + (threads.size() == 1 ? " thread" : " threads") + (waiting ? ", " + std::to_string(waiting) + " waiting for a mutex" : std::string()));
    });
}

}  // namespace blit

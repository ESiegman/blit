// Debugging in the app (debugger.hpp has the debugger's state and logic):
// its tabs (the fault report, the disassembly, memory, the debug console:
// made, brought to the front, their text put in), the program's terminal,
// a file shown at a line, the gutter clicked, the line it stopped on and
// the values drawn in the views, and the rest of blit lent to it (DebugUi,
// its Host).
#include <SDL3/SDL.h>

#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <optional>

#include <unistd.h>

#include "app.hpp"
#include "appnotebook.hpp"
#include "apppython.hpp"
#include "appprobe.hpp"
#include "apppacks.hpp"
#include "apprtos.hpp"
#include "apppio.hpp"
#include "svd.hpp"
#include "tabletabs.hpp"
#include "cmakeproj.hpp"
#include "scripthooks.hpp"
#include "debugger.hpp"
#include "flash.hpp"
#include "gpukit.hpp"
#include "fsio.hpp"
#include "build.hpp"
#include "highlight.hpp"
#include "rtt.hpp"
#include "trust.hpp"
#include "vim.hpp"

namespace blit {

struct App::DebugUi final : Debugger::Host {
    App& app;
    Debugger dbg;

    explicit DebugUi(App& a) : app(a), dbg(*this, a.debug_gen_) {}

    TabLooks looks() override { return app.tab_looks(); }
    void redraw() override { app.dirty_ = true; }
    bool modal() override { return app.cfg_.modal; }
    bool vim_normal_idle() override { return app.vim_->mode() == Vim::kNormal && !app.vim_->pending() && app.vim_->showcmd().empty(); }
    bool inline_values() override { return app.cfg_.debug_inline_values; }
    bool debuginfod() override { return app.cfg_.debug_debuginfod; }
    void notify(const std::string& text, int level) override { app.notify(text, level); }
    void ask(Ask what, const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answer) override {
        app.find_choose(what == kFile || what == kNewFile ? kFindOpen : what == kFolder ? kFindFolder : kFindInput, prompt, typed, std::move(answer));
        if (what == kNewFile) app.find_any_name();
    }
    void choose_item(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chose) override { app.find_choose_item(prompt, std::move(items), std::move(chose)); }
    void find_on_tab(std::function<void(const std::string&)> tab) override { app.find_on_tab(std::move(tab)); }
    std::string find_typed() override { return app.find_typed(); }
    void find_set_typed(const std::string& text) override { app.find_set_typed(text); }
    std::string chord_text(SDL_Keycode key, SDL_Keymod mod) override { return App::chord_text(key, mod); }
    std::string folder() override {
        const std::string* root = app.panel_root();
        return root ? *root : std::string();
    }
    std::string build_root() override { return app.build_root(); }
    std::string default_workdir() override { return app.default_workdir(); }
    int panel_px() override { return app.panel_px(); }
    int panel_tab() override { return app.panel_tab(); }
    bool panel_has_keyboard() override { return app.panel_has_keyboard(); }
    void panel_toggle() override { app.panel_toggle(); }
    void panel_show_debug() override { app.panel_show_debug(); }
    void panel_focus(bool on) override { app.panel_focus(on); }
    Debugger::Front front() override {
        Doc& d = *app.pane_->doc;
        return {d.id, &d.ed, !d.ed.path.empty() && d.has_own_text(), d.loading};
    }
    Editor* editor_of(u64 doc) override {
        Doc* d = app.find_doc(doc);
        return d ? &d->ed : nullptr;
    }
    void each_doc(const std::function<void(u64, Editor&)>& fn) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) fn(d->id, d->ed);
    }
    bool open_path(const std::string& path) override { return app.open_path(path.c_str()); }
    void show_value_table(const std::string& expr) override { app.value_table(expr); }
    void clip_set(const std::string& text) override { app.clip_set(text); }
    void job(std::function<std::function<void()>(std::stop_token)> work) override {
        app.cpp_job([work = std::move(work)](std::stop_token stop) -> std::function<void(App&)> {
            std::function<void()> then = work(stop);
            return [then = std::move(then)](App&) {
                if (then) then();
            };
        });
    }
    std::string source_mapped(const std::string& path) override { return app.path_mapped(path); }
    std::vector<std::pair<std::string, std::string>> source_maps() override {
        // (paths.map's, whole: a folder given from the project's made so; then those learnt.)
        std::vector<std::pair<std::string, std::string>> out;
        const std::string root = folder();
        for (const auto& [from, to] : app.cfg_.path_map)
            if (from.starts_with('/')) out.emplace_back(from, to.starts_with('/') ? to : to == "." || to.empty() ? root : root + "/" + to);
        for (const auto& m : app.path_learned_)
            if (m.first.starts_with('/') && std::ranges::none_of(out, [&](const auto& o) { return o.first == m.first; })) out.push_back(m);
        return out;
    }
    void source_chosen(const std::string& from, const std::string& to) override { app.path_choose(from, to); }
    void scroll_to_cursor() override { app.scroll_to_cursor(); }
    void tab(u64& id, const char* title, bool no_numbers) override {
        if (Doc* d = app.debug_tab(id, title)) d->no_numbers = no_numbers;  // (the debugger's own say: a listing keeps its numbers)
    }
    void tab_fill(u64 doc, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col, bool errors) override {
        Doc* d = app.find_doc(doc);
        if (!d) return;
        if (errors) d->style_bits[2] = kInkDiagnostic << kCellInkShift;
        app.debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), line, col);
    }
    u32 tab_width(u64 doc) override {
        Pane* where = nullptr;
        const Doc* d = app.find_doc(doc, &where);
        return d && where && where->doc == d ? app.wrap_width(*where) : 0;
    }
    void console_line(u64 doc, u64 start, const std::string& input, size_t at) override {
        Pane* where = nullptr;
        Doc* d = app.find_doc(doc, &where);
        if (!d) return;
        Editor& ed = d->ed;
        ed.replace(start, ed.buf.size(), input);
        ed.mark_saved();
        if (d->marks) d->marks->end = ed.buf.size();  // (what is typed is plain: no run of its own to move)
        ed.move_to(start + at, false);
        if (where && where->doc == d) {
            Pane* const keep = app.pane_;
            app.pane_ = where;
            app.scroll_to_cursor();
            app.pane_ = keep;
        }
        app.dirty_ = true;
    }
    void open_at(const std::string& path, u64 line, bool beside, bool when_read) override {
        app.hover_quiet();  // (no problem's popup over the line it stopped on)
        Pane* const keep = app.pane_;
        if (beside && (app.pane_ == app.dock_pane() || (app.pane_->doc && app.debug_console_doc(*app.pane_->doc))))
            for (const std::unique_ptr<Pane>& p : app.panes_)
                if (p.get() != keep && p.get() != app.dock_pane() && !p->floating && (app.pane_ == keep || p->id == dbg.debug_console_back())) app.pane_ = p.get();
        const bool moved = app.pane_ != keep;
        if (app.open_path(path.c_str())) {
            Doc& d = *app.pane_->doc;
            if (d.loading && when_read) {
                d.goto_line = line, d.goto_col = 0, d.goto_utf16 = false;
            } else if (!d.loading) {
                d.ed.move_to(d.ed.buf.line_start(std::min<u64>(line, d.ed.buf.line_count() - 1)), false);
                app.scroll_to_cursor(true);  // (a stop at the edge brought a third of the way down, what follows it in view)
            }
        }
        if (moved)
            for (const std::unique_ptr<Pane>& p : app.panes_)
                if (p.get() == keep) app.pane_ = keep;
    }
    u64 terminal(const std::string& dir, const std::string& command, const std::string& title) override { return app.debug_terminal(dir, command, title); }
    void terminal_ended(u64 doc, std::function<void(int)> fn) override { app.term_ended_[doc] = std::move(fn); }
    void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> fn) override { app.notify_act(text, level, action, std::move(fn)); }
    void console(bool toggle) override { app.debug_console(toggle); }
    i64 term_pid(u64 doc) override { return app.term_pid(doc); }
    std::string term_tty(u64 doc) override { return app.term_tty(doc); }
    const BuildTask* run_config() override { return app.run_config(); }
    std::string build_program() override { return app.build_program(); }
    std::vector<std::string> build_programs() override { return app.build_programs(); }
    const BuildTask* board_config() override { return app.board_config(); }
    void build_first(const std::string& what, std::function<void()> go, const BuildTask* config) override { app.build_first(what, std::move(go), config); }
    bool build_first_busy() override { return app.build_first_busy(); }
    void build_first_settle() override { app.build_first_settle(); }
    bool build_ready_for(const std::string& root) override { return app.build_ready_for(root); }
    void build_when_ready(std::function<void()> go) override { app.build_when_ready(std::move(go)); }
    void flash_board(std::function<void(bool)> then) override { app.flash_board(FlashMode::kFlash, false, std::move(then)); }
    bool flash_busy() override { return app.flash_busy(); }
    void flash_forget() override { app.flash_forget(); }
    void probe_choose() override { app.probe_picker().choose(); }
    BoardStreams rtt_streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone) override { return app.rtt_streams(c, elf, preset, standalone); }
    void rtt_session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan) override { app.rtt_session(c, elf, attach, plan); }
    bool rtt_session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, std::function<void()> go) override { return app.rtt_session_ready(c, elf, preset, std::move(go)); }
    std::string py_adapter(const std::string& dir, std::string* python) override { return app.python().adapter(dir, python); }
    bool py_debug_ready(const std::string& dir, std::function<void()> then) override { return app.python().debug_ready(dir, std::move(then)); }
    std::string py_debugpy_why(const std::string& remote) override { return app.python().debugpy_why(remote); }
    std::string python_exe(const std::string& root) override {
        const std::optional<PyFound> py = app.python().known(root);
        return py && !py->exe.empty() && py->from != "uv" ? py->exe : std::string();
    }
    std::vector<std::string> pytest_args() override { return command_words(app.cfg_.python_pytest_args); }
    std::string python_named(const std::string& python, const std::string& root) override { return App::python_named(python, root); }
    bool ran_there(const std::string& dir) override { return app.ran_there(dir); }
    void board_stopped(bool stopped) override {
        app.rtos().stopped(stopped);
        app.emb_stopped(stopped);
        app.pio().stopped(stopped);
    }
    void plot_show(const std::string& path) override { app.wave_show(path, false, false); }
    void plot_changed(const std::string& path) override { app.wave_changed(path); }
    void unnotify_starting(const std::string& start) override { app.unnotify_starting(start); }
    // (On cpp_job's workers; what comes back is run only while the debugger is.)
    void background(std::function<std::function<void()>(std::stop_token)> job) override {
        std::weak_ptr<DebugUi> ui = app.debugui_;
        app.cpp_job([job = std::move(job), ui](std::stop_token stop) -> std::function<void(App&)> {
            std::function<void()> then = job(stop);
            if (!then) return {};
            return [then = std::move(then), ui](App&) {
                if (ui.lock()) then();
            };
        });
    }
    bool run_config_choose(const std::string& name) override { return app.run_config_choose(name); }
};

void App::debug_create() { debugui_ = std::make_shared<DebugUi>(*this); }

// One of the debugger's tabs (by its document's id, which is set when it is
// made) brought to the front; made, beside the one in front, if it is not open.
Doc* App::debug_tab(u64& id, const char* title) {
    Pane* p = nullptr;
    size_t at = 0;
    if (Doc* d = id ? find_doc(id, &p, &at) : nullptr) {
        focus_pane(p);
        tab_show(at);
        panel_focus(false);
        return d;
    }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = true;
    d->no_numbers = true;  // (a view, not a file: no line numbers; nor a place and a language in the status bar)
    id = d->id;
    tab_show(pane_->tab + 1);
    panel_focus(false);
    return d;
}
// Such a tab given its text, coloured in runs (from off[i] on, style[i]: 3 the
// accent, 4 quieter), its cursor on `line` (where it was, for -1), `col` along it.
void App::debug_tab_fill(Doc& d, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col_at) {
    const u64 was = d.ed.buf.line_of(d.ed.cursor()), col = d.ed.cursor() - d.ed.buf.line_start(was);
    if (!text.empty() && text.back() == '\n') text.pop_back();
    d.measurer = {};  // (it may be reading the text that goes)
    d.ed.open_bytes({}, text);
    d.ed.mark_saved();
    auto h = std::make_unique<Highlights>();
    h->base = 0;
    h->end = text.size();
    h->off = std::move(off);
    h->style = std::move(style);
    h->seal();
    d.marks = std::move(h);
    d.style_bits[3] = kInkAccent << kCellInkShift;
    d.style_bits[4] = kInkMuted << kCellInkShift;
    d.widest_rev = d.indent_rev = ~0ull;
    const u64 to = std::min<u64>(line >= 0 ? static_cast<u64>(line) : was, d.ed.buf.line_count() - 1);
    const u64 start = d.ed.buf.line_start(to);
    d.ed.move_to(std::min<u64>(start + (line >= 0 ? col_at : col), d.ed.line_end(to)), false);
    Pane* where = nullptr;
    find_doc(d.id, &where);
    if (where) {
        where->cache_rev = ~0ull;
        if (where->doc == &d) {
            Pane* const keep = pane_;
            pane_ = where;
            scroll_to_cursor();
            pane_ = keep;
        }
    }
    ++debug_gen_;
    dirty_ = true;
}
// A terminal tab for the program's input and output: in the terminals'
// split, as the build's output is; the keyboard stays where it was.
u64 App::debug_terminal(const std::string& dir, const std::string& command, const std::string& title) {
    Pane* const editing = pane_;
    Pane* into = dock_show(editing);
    if (!into) into = editing;  // (no room for another split)
    pane_ = into;
    const u64 id = term_open(dir, command, title);
    bool editing_still = false;
    for (const std::unique_ptr<Pane>& p : panes_) editing_still |= p.get() == editing;
    focus_pane(editing_still ? editing : panes_.front().get());
    return id;
}
// A click in that cell sets a breakpoint on its line, or takes it away. A
// test's mark there runs the test and a fold's opens it, as before (where
// a breakpoint is drawn in their place, the click is the breakpoint's).
bool App::debug_gutter_click(const SDL_MouseButtonEvent& b) {
    if (!debugui_ || b.button != SDL_BUTTON_LEFT || !gutter_px()) return false;
    Doc& d = *pane_->doc;
    const bool disasm = debugui_->dbg.debug_disasm_doc() && d.id == debugui_->dbg.debug_disasm_doc();
    if (!disasm && (d.ed.path.empty() || d.drawn_over() || d.loading)) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_), cw = text_cw(), ch = text_ch();
    if (px < pane_->x0 || px >= pane_->x0 + cw + look().edge || py < pane_->text_y || py >= pane_->y1) return false;
    const i64 y = py - pane_->text_y + std::llround(pane_->scroll_y);
    if (y < 0 || static_cast<u64>(y / ch) >= view_line_count()) return false;
    const u64 line = line_of_row(static_cast<u64>(y / ch));
    if (line >= d.ed.buf.line_count()) return false;
    if (!debug_gutter(d, line)) {
        if (test_gutter(d, line)) return false;
        if (const Folds* f = folds_on(); f && f->header(line)) return false;
    }
    // (With Alt, a breakpoint there disabled or enabled again.)
    if (!disasm && (SDL_GetModState() & SDL_KMOD_ALT) && std::ranges::contains(debug_break_lines(d), line)) return debug_enable_break(static_cast<i64>(line)), true;
    debug_toggle_break(static_cast<i64>(line));
    return true;
}
// The debug console's tab, the keyboard on it: in the terminals' split
// (made, or brought back as it was, as for a terminal) unless it was moved
// elsewhere. From there (toggle), the keyboard goes back to the split it
// came from.
void App::debug_console(bool toggle) {
    DebugUi& u = *debugui_;
    Pane* const from = pane_;
    if (toggle && from->doc && debug_console_doc(*from->doc) && !panel_has_keyboard() && !find_open_) {
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->id == u.dbg.debug_console_back() && p.get() != from) focus_pane(p.get());
        dirty_ = true;
        return;
    }
    Pane* where = nullptr;
    size_t at = 0;
    const u64 con = u.dbg.debug_console_tab();
    Doc* d = con ? find_doc(con, &where, &at) : nullptr;
    if (!d) {
        Pane* const dock = dock_show(from);  // (and the console with it, if it is there)
        d = con ? find_doc(con, &where, &at) : nullptr;
        if (!d) {
            where = dock ? dock : from;
            pane_ = where;
            at = where->docs.size();
            d = add_doc(at);
            d->title = "Debug console";
            d->read_only = true;
            d->no_numbers = true;
            u.dbg.debug_console_made(d->id, 0);
            pane_ = from;
        }
    }
    if (where != from) u.dbg.debug_console_made(0, from->id);
    pane_ = where;
    tab_show(at);
    pane_ = from;
    place_panes(px_w_, px_h_);  // (a split just made had no tab to place its text by)
    focus_pane(where);
    panel_focus(false);
    u.dbg.debug_console_typing();
    debug_console_fill(true);
    dirty_ = true;
}
// The line it stopped on and the values, in each view.
void App::debug_marks(FrameDesc& fd) {
    if (!debugui_) return;
    Debugger::View views[kMaxViews];
    const u32 n = std::min<u32>(fd.view_count, kMaxViews);
    for (u32 vi = 0; vi < n; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        if (Doc* d = find_doc(g.doc)) views[vi] = {d->id, &d->ed, &d->syntax, &g};
    }
    debugui_->dbg.debug_marks({views, n});
}

void App::debug_wait(const std::string& state) {
    build_first_settle();  // (what F5 builds first, and the session after it)
    // (F5 on a board: its flash, then the session.)
    settle_until([&] { return !(debugui_->dbg.debug_board_waiting() && (flash_busy() || build_first_busy())); }, 120'000);
    settle_until([&] { return debugui_->dbg.debug_settled(state); }, 20'000);
    // (And every request then made answered: the variables' values.)
    settle_until([&] { return debugui_->dbg.debug_answered(); }, 2'000);
}

u32 App::debug_gutter(const Doc& d, u64 line) { return debugui_ ? debugui_->dbg.debug_gutter(d.id, const_cast<Editor&>(d.ed), line) : 0; }
std::vector<u64> App::debug_break_lines(const Doc& d) { return debugui_ ? debugui_->dbg.debug_break_lines(d.id, d.ed) : std::vector<u64>{}; }
bool App::debug_console_doc(const Doc& d) const { return debugui_ && debugui_->dbg.debug_console_doc(d.id); }
bool App::debug_board_ending() const { return debugui_ && debugui_->dbg.debug_board_ending(); }
void App::debug_board_free(std::function<void()> then) {
    if (!debugui_) return then();
    debugui_->dbg.debug_board_free(std::move(then));
}
bool App::debug_board_holding(const std::string& what, bool again, std::function<void()> go) {
    if (!debugui_) return false;
    const std::string name = debugui_->dbg.debug_board_name();
    if (name.empty()) {
        if (!debug_board_ending()) return false;
        debug_board_free(std::move(go));  // (the last session still letting go of it)
        return true;
    }
    // (Its gdb server has the probe: the tool would say it is busy, or with
    // ST's shared ST-LINK server, write under the session.)
    find_choose_item("Debugging " + name + " holds the probe", {"Don't", "Stop debugging, " + what + (again ? ", then debug again" : "")}, [this, again, go](int i) {
        if (i != 1) return;
        debug_end();
        if (again) return debug_board(false);  // (built, flashed, debugged: once the probe is let go of)
        debug_board_free(go);
    });
    return true;
}
void App::debug_take(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env, const BuildTask::Debug& how, const std::string& from) {
    debugui_->dbg.debug_take(program, args, cwd, env, how, from);
}
void App::debug_take_once(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env) { debugui_->dbg.debug_take_once(program, args, cwd, env); }
std::string App::debug_target() const { return debugui_->dbg.debug_target(); }
void App::debug_forget(const std::string& was, const std::string& now) { debugui_->dbg.debug_forget(was, now); }

// ---------------------------------------------------------------- the debugger's own (debugger.hpp)

bool App::debug_running() const { return debugui_->dbg.debug_running(); }
u64 App::debug_stops() const { return debugui_ ? debugui_->dbg.debug_stops() : 0; }
bool App::debug_stopped() const { return debugui_ && debugui_->dbg.debug_stopped(); }
std::string App::debug_gpu_focus() const { return debugui_->dbg.debug_gpu_focus(); }
void App::debug_toggle_break(i64 line) { debugui_->dbg.debug_toggle_break(line); }
void App::debug_edit_break(int part) { debugui_->dbg.debug_edit_break(part); }
void App::debug_breaks_every(bool remove) { debugui_->dbg.debug_breaks_every(remove); }
void App::debug_send_breaks(const std::string& path) { debugui_->dbg.debug_send_breaks(path); }
bool App::debug_chosen_break(i64 at, std::string* path, u32* line) { return debugui_->dbg.debug_chosen_break(at, path, line); }
void App::debug_enable_break(i64 line) { debugui_->dbg.debug_enable_break(line); }
bool App::debug_temp_break(u32 line) { return debugui_->dbg.debug_temp_break(line); }
void App::debug_temp_clear() { debugui_->dbg.debug_temp_clear(); }
void App::debug_temp_drop(const std::string& path, u32 line) { debugui_->dbg.debug_temp_drop(path, line); }
std::vector<u32> App::debug_temp_lines(const std::string& path) const { return debugui_ ? debugui_->dbg.debug_temp_lines(path) : std::vector<u32>{}; }
bool App::debug_stop_place(std::string* path, u32* line) const { return debugui_ && debugui_->dbg.debug_stop_place(path, line); }
void App::debug_breaks_said(const std::string& path, const std::vector<u32>& asked, bool ok, const json::Value& answers, const std::string& message) { debugui_->dbg.debug_breaks_said(path, asked, ok, answers, message); }
void App::debug_breaks_moved(const std::string& path, const std::vector<std::pair<u32, u32>>& moves) { debugui_->dbg.debug_breaks_moved(path, moves); }
void App::debug_break_event(const json::Value& body) { debugui_->dbg.debug_break_event(body); }
std::string App::debug_session_text() const { return debugui_->dbg.debug_session_text(); }
void App::debug_session_take(const std::vector<std::string>& lines) {
    if (debugui_) debugui_->dbg.debug_session_take(lines);
}
void App::debug_start() {
    // (Another tool's launch configuration: debugged only in a trusted folder.)
    if (const BuildTask* c = run_config(); c && c->foreign && !debug_running() && !trusted_for(build_root(), *c)) return;
    // (The folder's .gdbinit or .lldbinit, in a folder not trusted: asked,
    // what it gives the debugger shown; Not now debugs without it, trust.hpp.)
    if (const std::string* root = panel_root(); root && !root->empty() && !is_remote(*root) && !debug_running() && folder_held_back(*root))
        for (const char* f : {".gdbinit", ".lldbinit"}) {
            std::string text;
            if (!fs_read(*root + "/" + f, &text, 2048)) continue;
            const std::string asked = "Trust " + *root + "?\n\nIts " + f + " gives the debugger these commands, which can run any program as you:\n\n" + text +
                                      "\n\nTrusting the folder lets them, and its other files, run, now and from now on. Not now debugs without them.";
            if (confirm(asked, "Trust and debug", "Not now", false)) trust_folder(*root);
            break;
        }
    // F5 in a Python file with breakpoints that the run configuration does
    // not run (a module's, another file's): which, asked, not the
    // configuration's taken without a word while the breakpoints never stop.
    if (const BuildTask* c = run_config(); c && !debug_running() && pane_ && pane_->doc && pane_->doc->ed.path.ends_with(".py") && !debug_break_lines(*pane_->doc).empty()) {
        const std::string path = full_path(pane_->doc->ed.path);
        const bool python = c->program.starts_with("-m ") || c->program.ends_with(".py");
        if (python && c->program != path) {
            const std::string name = path.substr(path.find_last_of('/') + 1);
            find_choose_item("Debug", {"This file, " + name, "The run configuration " + c->name}, [this, path](int i) {
                if (i == 0) {
                    debug_take_once(path, "", parent_of(path), {});
                    debugui_->dbg.debug_start();
                } else if (i == 1) {
                    debugui_->dbg.debug_start();
                }
            });
            return;
        }
    }
    debugui_->dbg.debug_start();
}
bool App::debug_open(const std::string& near, const std::string& dir, bool python, const std::string& adapter) { return debugui_->dbg.debug_open(near, dir, python, adapter); }
void App::debug_pytest(const std::string& root, const std::string& id) { debugui_->dbg.debug_pytest(root, id); }
void App::debug_begin(const std::string& request, const std::string& arguments) { debugui_->dbg.debug_begin(request, arguments); }
void App::debug_send_after() { debugui_->dbg.debug_send_after(); }
void App::debug_launch() { debugui_->dbg.debug_launch(); }
const BuildTask* App::debug_board_config() { return debugui_->dbg.debug_board_config(); }
void App::debug_board(bool attach) { debugui_->dbg.debug_board(attach); }
void App::debug_board_under_reset() { debugui_->dbg.debug_board_under_reset(); }
bool App::debug_board_plan(bool attach, BuildTask* c, std::string* elf, BoardDebug* plan) { return debugui_->dbg.debug_board_plan(attach, c, elf, plan); }
std::string App::debug_board_dump(bool attach) { return debugui_->dbg.debug_board_dump(attach); }
void App::debug_board_begin(const BuildTask& c, const BoardDebug& plan, const std::string& elf, bool attach) { debugui_->dbg.debug_board_begin(c, plan, elf, attach); }
std::string App::debug_board_name() const { return debugui_->dbg.debug_board_name(); }
bool App::debug_board_stopped(const json::Value& body) { return debugui_->dbg.debug_board_stopped(body); }
void App::debug_variables(i64 ref, i64 named, std::function<void(std::vector<DebugVar>)> then) { debugui_->dbg.debug_variables(ref, named, std::move(then)); }
void App::debug_registers(i64 frame, std::function<void(std::map<std::string, u64, std::less<>>)> then) { debugui_->dbg.debug_registers(frame, std::move(then)); }
void App::debug_read_words(u64 addr, u32 count, std::function<void(std::vector<i64>)> then) { debugui_->dbg.debug_read_words(addr, count, std::move(then)); }
void App::debug_fault_look() { debugui_->dbg.debug_fault_look(); }
void App::debug_fault_cm(u64 gen) { debugui_->dbg.debug_fault_cm(gen); }
void App::debug_fault_done(u64 gen) { debugui_->dbg.debug_fault_done(gen); }
void App::debug_fault_take() { debugui_->dbg.debug_fault_take(); }
void App::debug_fault_open() { debugui_->dbg.debug_fault_open(); }
void App::debug_fault_fill(bool fresh) { debugui_->dbg.debug_fault_fill(fresh); }
void App::debug_fault_relayout() { debugui_->dbg.debug_fault_relayout(); }
bool App::debug_fault_key(const SDL_KeyboardEvent& k) { return debugui_->dbg.debug_fault_key(k); }
void App::debug_periph_open() {
    debugui_->dbg.debug_periph_open();
    // (No SVD for the chip: its core's registers alone. The chip's pack has
    // its SVD, a button away, rather than a command to know of.)
    if (const Svd* s = debug_svd_now(); s && s->device.starts_with("Cortex-M core (no SVD"))
        notify_act("Only the core's registers: there is no SVD for this chip yet. Its CMSIS pack has one", 0, "Find the pack", [this] { packs().find(); });
}
bool App::debug_periph_key(const SDL_KeyboardEvent& k) {
    if (!debugui_->dbg.debug_periph_key(k)) return false;
    term_drop_text_ = true;  // (a key's text, h, r, p or /, is not typed after it)
    return true;
}
std::string App::debug_periph_dump() { return debugui_->dbg.debug_periph_dump(); }
bool App::debug_board_stopped() { return debugui_ && debugui_->dbg.debug_board_stopped(); }
std::string App::debug_fault_title() { return debugui_ ? debugui_->dbg.debug_fault_title() : std::string(); }
const Svd* App::debug_svd_now() { return debugui_ && debugui_->dbg.debug_board_stopped() ? debugui_->dbg.debug_svd() : nullptr; }
void App::debug_read_bytes(u64 addr, u64 len, std::function<void(std::string, u64)> then) { debugui_->dbg.debug_read_bytes(addr, len, std::move(then)); }
void App::debug_repl(const std::string& line, std::function<void(bool, std::string)> then) { debugui_->dbg.debug_repl(line, std::move(then)); }
void App::debug_live_open() { debugui_->dbg.debug_live_open(); }
void App::debug_live_add() { debugui_->dbg.debug_live_add(); }
void App::debug_live_add_many(const std::vector<std::string>& exprs) { debugui_->dbg.debug_live_add_many(exprs); }
bool App::debug_live_key(const SDL_KeyboardEvent& k) {
    if (!debugui_->dbg.debug_live_key(k) && !debugui_->dbg.debug_signals_key(k)) return false;  // (the live watch's, the signals tab's)
    term_drop_text_ = true;
    return true;
}
std::string App::debug_live_dump() { return debugui_->dbg.debug_live_dump(); }
std::string App::debug_agent_json(std::string_view what) {
    if (!debugui_) return R"({"ok":true,"state":"idle","note":"no debug session"})";
    return debugui_->dbg.agent_json(what);
}
void App::debug_probe_here() {
    const Editor& ed = pane_->doc->ed;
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
    debugui_->dbg.debug_probe(e);
}
void App::debug_probes_clear() { debugui_->dbg.debug_probes_clear(); }
std::string App::debug_probe_dump() { return debugui_->dbg.debug_probe_dump(); }
std::vector<Debugger::ProbeNote> App::debug_probe_notes(u32 vi) const { return debugui_ ? debugui_->dbg.debug_probe_notes(vi) : std::vector<Debugger::ProbeNote>{}; }
void App::debug_live_plot() { debugui_->dbg.debug_live_plot(); }
void App::debug_live_trigger() { debugui_->dbg.debug_live_trigger(); }
std::string App::debug_live_scope_dump() { return debugui_->dbg.debug_live_scope_dump(); }
bool App::debug_inspect_value(const std::string& expr, std::function<void(bool, std::string, std::string)> then) { return debugui_->dbg.debug_inspect_value(expr, std::move(then)); }
bool App::debug_hover_value(const std::string& expr, std::function<void(std::string, std::string)> then) { return debugui_->dbg.debug_hover_value(expr, std::move(then)); }
bool App::debug_periph_hover(const std::string& periph, const std::string& reg, std::function<void(std::vector<std::string>)> then) { return debugui_->dbg.debug_periph_hover(periph, reg, std::move(then)); }
void App::debug_fault_goto(u64 addr) { debugui_->dbg.debug_fault_goto(addr); }
std::string App::debug_fault_dump(bool report) { return debugui_->dbg.debug_fault_dump(report); }
bool App::debug_fault_line(const std::string& name) { return debugui_->dbg.debug_fault_line(name); }
std::string App::debug_disasm_dump() { return debugui_->dbg.debug_disasm_dump(); }
void App::debug_restart() { debugui_->dbg.debug_restart(); }
std::string App::debug_in_terminal(const std::string& arguments) { return debugui_->dbg.debug_in_terminal(arguments); }
void App::debug_attach_pick() { debugui_->dbg.debug_attach_pick(); }
void App::debug_ranks() { debugui_->dbg.debug_ranks(); }
void App::debug_attach(i64 pid) { debugui_->dbg.debug_attach(pid); }
void App::debug_core_pick() { debugui_->dbg.debug_core_pick(); }
void App::debug_pyspy_pick() { debugui_->dbg.debug_pyspy_pick(); }
void App::debug_py_listen_pick() { debugui_->dbg.debug_py_listen_pick(); }
void App::debug_py_listen_wait(const std::string& host, i64 port, int wait_s) { debugui_->dbg.debug_py_listen(host, port, wait_s); }
// "Debug the CMake configure": the active build folder's (else build/) configured under CMake's debugger.
void App::cmake_debug() {
    const std::string root = build_root();
    if (root.empty() || fs_kind(root + "/CMakeLists.txt") != 1) return notify("Debugging the configure is CMake's: open a folder with a CMakeLists.txt", 1);
    std::string build = cmake_active_build(root);
    if (build.empty()) build = root + "/build";
    debugui_->dbg.debug_cmake(root, build);
}
void App::debug_py_attach_pick() { debugui_->dbg.debug_py_attach_pick(); }
void App::debug_native_too() { debugui_->dbg.debug_native_too(); }
void App::debug_rr_record() { debugui_->dbg.debug_rr_record(); }
void App::debug_rr_pick() { debugui_->dbg.debug_rr_pick(); }
void App::debug_rr_replay(const std::string& trace) { debugui_->dbg.debug_rr_replay(trace); }
void App::debug_reverse(const std::string& how) { debugui_->dbg.debug_reverse(how); }
void App::debug_core(const std::string& program, const std::string& core) { debugui_->dbg.debug_core(program, core); }
void App::debug_send_functions() { debugui_->dbg.debug_send_functions(); }
void App::debug_break_function() { debugui_->dbg.debug_break_function(); }
void App::debug_set_value(u32 var) { debugui_->dbg.debug_set_value(var); }
void App::debug_watch_writes(u32 var) { debugui_->dbg.debug_watch_writes(var); }
void App::debug_send_data() { debugui_->dbg.debug_send_data(); }
void App::debug_run_to_cursor() { debugui_->dbg.debug_run_to_cursor(); }
void App::debug_jump_to_cursor() { debugui_->dbg.debug_jump_to_cursor(); }
bool App::debug_disasm_front() const { return debugui_->dbg.debug_disasm_front(); }
void App::debug_disasm_open() { debugui_->dbg.debug_disasm_open(); }
void App::debug_log_open() { debugui_->dbg.debug_log_open(); }
void App::debug_waves_open() { debugui_->dbg.debug_waves_open(); }
void App::debug_vregs_open() { debugui_->dbg.debug_vregs_open(); }
void App::debug_lanevals_open() { debugui_->dbg.debug_lanevals_open(); }
void App::debug_disp_open() { debugui_->dbg.debug_disp_open(); }
bool App::debug_waves_key(const SDL_KeyboardEvent& k) { return debugui_->dbg.debug_waves_key(k); }
void App::debug_toggle_hip_errors() { debugui_->dbg.debug_toggle_hip_errors(); }
void App::debug_disasm_ask(bool from_ip) { debugui_->dbg.debug_disasm_ask(from_ip); }
void App::debug_send_instructions() { debugui_->dbg.debug_send_instructions(); }
void App::debug_memory_pick() { debugui_->dbg.debug_memory_pick(); }
void App::debug_memory_at(const std::string& expr, const std::string& name) { debugui_->dbg.debug_memory_at(expr, name); }
void App::debug_target(std::string* program, std::string* args, std::string* cwd) const {
    if (debugui_) debugui_->dbg.debug_target(program, args, cwd);
}
void App::debug_memory_open(u64 addr, const std::string& name) { debugui_->dbg.debug_memory_open(addr, name); }
void App::debug_memory_show(u64 addr, std::vector<i32> now, i64 line, i32 byte) { debugui_->dbg.debug_memory_show(addr, std::move(now), line, byte); }
void App::debug_memory_page(int by) { debugui_->dbg.debug_memory_page(by); }
void App::debug_memory_ask(i64 line, i32 byte) { debugui_->dbg.debug_memory_ask(line, byte); }
void App::debug_memory_write() { debugui_->dbg.debug_memory_write(); }
void App::debug_memory_type() { debugui_->dbg.debug_memory_type(); }
void App::debug_memory_as(bool picture) { debugui_->dbg.debug_memory_as(picture); }
void App::debug_memory_units() { debugui_->dbg.debug_memory_units(); }
void App::debug_memory_save() { debugui_->dbg.debug_memory_save(); }
void App::debug_disasm_at() { debugui_->dbg.debug_disasm_at(); }
void App::debug_end() { debugui_->dbg.debug_end(); }
void App::debug_park() { debugui_->dbg.debug_park(); }
void App::debug_switch(size_t i) { debugui_->dbg.debug_switch(i); }
void App::debug_each_other(const std::function<void()>& fn) { debugui_->dbg.debug_each_other(fn); }
void App::debug_start_another() { debugui_->dbg.debug_start_another(); }
void App::debug_sync_session(bool* stopped) { debugui_->dbg.debug_sync_session(stopped); }
void App::debug_command(const std::string& what) { debugui_->dbg.debug_command(what); }
void App::debug_frame(u32 i, bool show) { debugui_->dbg.debug_frame(i, show); }
void App::debug_stack() { debugui_->dbg.debug_stack(); }
void App::debug_thread(u32 i) { debugui_->dbg.debug_thread(i); }
void App::debug_name_waves() { debugui_->dbg.debug_name_waves(); }
void App::debug_watch_eval() { debugui_->dbg.debug_watch_eval(); }
void App::debug_watch_add(const std::string& expr) { debugui_->dbg.debug_watch_add(expr); }
void App::debug_expand(u32 i) { debugui_->dbg.debug_expand(i); }
void App::debug_sync() { debugui_->dbg.debug_sync(); }
void App::debug_evaluate(const std::string& start) { debugui_->dbg.debug_evaluate(start); }

// "Show the array at the cursor as a picture": paused under debugpy, the
// array saved by the program itself in the frame chosen (Debugger::
// debug_picture); else a notebook's kernel's (nb_value_at_cursor). It opens
// in the inspector (inspect.hpp).
void App::array_picture() {
    if (!debugui_ || !debugui_->dbg.debug_python_paused()) return pane_->doc->nb ? notebooks().value_at_cursor(true) : notify("Not a notebook, and no Python program paused in the debugger", 1);
    const std::string expr = notebooks().expr_at_cursor();
    if (expr.empty()) return notify("No name at the cursor", 1);
    notify("Working out " + expr + "\xE2\x80\xA6");
    debugui_->dbg.debug_picture(expr, [this, expr](const std::string& path, const std::string& why) {
        unnotify("Working out " + expr + "\xE2\x80\xA6");
        if (path.empty()) return notify(expr + ": " + why, 1);
        if (!open_path(path.c_str())) return;
        pane_->doc->title = "Picture: " + expr;
        dirty_ = true;
    });
}
// A paused Python program's value (an expression in the frame shown) as a
// table: written as CSV by the program, opened in the table view.
void App::value_table(const std::string& expr, bool plot) {
    if (!debugui_ || !debugui_->dbg.debug_python_paused()) return notify("No Python program paused in the debugger", 1);
    notify("Working out " + expr + "\xE2\x80\xA6");
    debugui_->dbg.debug_table(expr, [this, expr, plot](const std::string& path, const std::string& why) {
        unnotify("Working out " + expr + "\xE2\x80\xA6");
        if (path.empty()) return notify(expr + ": " + why, 1);
        if (!open_path(path.c_str())) return;
        pane_->doc->title = "Value: " + expr;
        // (Plotted: its first column of values, against its index, as p in the table would.)
        if (plot && pane_->doc->table) TableTabs::plot_when_read(*pane_->doc->table, -1, {1});
        dirty_ = true;
    });
}

// "Plot the array at the cursor": a paused Python program's vector (or a
// list, a Series) as a table, its values plotted under it.
void App::value_plot() {
    if (!debugui_ || !debugui_->dbg.debug_python_paused()) return notify("No Python program paused in the debugger", 1);
    const std::string expr = notebooks().expr_at_cursor();
    if (expr.empty()) return notify("No name at the cursor", 1);
    value_table(expr, true);
}

// "Show the value at the cursor": a paused Python program's (as a table),
// else a notebook's kernel's.
void App::value_at_cursor() {
    if (debugui_ && debugui_->dbg.debug_python_paused() && !pane_->doc->nb) {
        const std::string expr = notebooks().expr_at_cursor();
        if (expr.empty()) return notify("No name at the cursor", 1);
        return value_table(expr);
    }
    notebooks().value_at_cursor();
}

void App::debug_complete(const std::string& typed) { debugui_->dbg.debug_complete(typed); }
void App::debug_panel_draw(struct TextBox& box, bool focused) { debugui_->dbg.debug_panel_draw(box, focused); }
void App::debug_do(u32 i) { debugui_->dbg.debug_do(i); }
void App::debug_panel_click(int row, int col, const SDL_MouseButtonEvent& b) { debugui_->dbg.debug_panel_click(row, col, b); }
bool App::debug_panel_key(const SDL_KeyboardEvent& k) { return debugui_->dbg.debug_panel_key(k); }
void App::debug_panel_wheel(float dy) { debugui_->dbg.debug_panel_wheel(dy); }
void App::debug_set(const std::string& what, const std::string& value) { debugui_->dbg.debug_set(what, value); }
std::string App::debug_dump() { return debugui_->dbg.debug_dump(); }
std::string App::debug_breaks_dump() { return debugui_->dbg.debug_breaks_dump(); }
std::string App::debug_inline_dump() { return debugui_->dbg.debug_inline_dump(); }
Debugger& App::dbg() { return debugui_->dbg; }
std::string App::debug_rows_dump(const std::string& from, u32 n) { return debugui_->dbg.debug_rows_dump(from, n); }
bool App::debug_pick(const std::string& section, u32 n, const std::string& name) { return debugui_->dbg.debug_pick(section, n, name); }
void App::debug_send_exceptions() { debugui_->dbg.debug_send_exceptions(); }
void App::debug_exception_info(i64 thread) { debugui_->dbg.debug_exception_info(thread); }
bool App::debug_console_key(const SDL_KeyboardEvent& k) { return debugui_->dbg.debug_console_key(k); }
bool App::debug_console_text(const char* text) { return debugui_->dbg.debug_console_text(text); }
void App::debug_console_fill(bool to_input) { debugui_->dbg.debug_console_fill(to_input); }
void App::debug_console_line() { debugui_->dbg.debug_console_line(); }
void App::debug_console_send() { debugui_->dbg.debug_console_send(); }
void App::debug_console_complete() { debugui_->dbg.debug_console_complete(); }
void App::debug_console_value(u64 id) { debugui_->dbg.debug_console_value(id); }

// ---------------------------------------------------------------- a bundle to share

// "Save the debug state as a bundle to share…": a .tar.gz of what someone
// else needs to see where a debugging session is: the breakpoints and
// watches, the Debug tab as it is (threads, the stack, the variables, the
// watches' values), the session's state, the task and run configuration
// built and debugged (and the project's run configurations and presets),
// and the last lines of the debug console, the last run's output and
// blit's messages. Written beside the project unless another name is typed.
void App::debug_bundle() {
    const std::string root = build_root();
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    const std::string name = std::string("blit-debug-") + stamp;
    const std::string where = is_remote(root) || root.empty() ? std::string(SDL_getenv("HOME") ? SDL_getenv("HOME") : "/tmp") : root;
    find_choose(kFindInput, "Save the debug state as", where + "/" + name + ".tar.gz", [this, root, name](const std::string& typed) {
        if (typed.empty()) return;
        std::string dest = typed;
        if (dest.starts_with("~/") && SDL_getenv("HOME")) dest = std::string(SDL_getenv("HOME")) + dest.substr(1);
        if (is_remote(dest)) return notify("The bundle is written on this machine: name a file here", 1);
        auto tail = [](const std::string& text, size_t lines) {
            size_t at = text.size(), n = 0;
            while (at > 0 && n <= lines)
                if (text[--at] == '\n') ++n;
            return n > lines ? text.substr(at + 1) : text;
        };
        std::vector<std::pair<std::string, std::string>> files;
        std::string readme = "A debugging session's state, saved by blit to be shared.\n\nProject: " + root + "\nTask: " + build_chosen() + "\n";
        if (debugui_) {
            readme += "Session: " + debug_dump() + "\n";
            files.push_back({"debug-tab.txt", debugui_->dbg.debug_rows_text()});
        }
        // (blit's own record of them, with each breakpoint written as a
        // person reads it: the file and its line counted from 1.)
        std::string marks;
        const std::string kept = debug_session_text();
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
        std::string build = "Task: " + build_chosen() + "\n";
        if (!is_remote(root))
            for (const char* f : {kRunConfigs, "CMakePresets.json", "CMakeUserPresets.json", ".vscode/launch.json"}) {
                std::string text;
                if (fs_read(root + "/" + f, &text)) files.push_back({std::string("project/") + f, text});
            }
        files.push_back({"build.txt", build});
        files.push_back({"last-run-output.txt", tail(build_dump("text"), 400)});
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs)
                if (debug_console_doc(*d)) files.push_back({"debug-console.txt", tail(d->ed.buf.text(0, d->ed.buf.size()), 400)});
        if (script_) {
            std::string m;
            const std::vector<std::string>& all = script_->messages;
            for (size_t i = all.size() > 200 ? all.size() - 200 : 0; i < all.size(); ++i) m += all[i] + "\n";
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
                return notify("Cannot write the bundle: " + err, 1);
            }
        const size_t count = files.size();
        script_run({"tar", "-czf", dest, "-C", tmp, name}, {}, [this, tmp, dest, count](int code, const std::string&, const std::string& e) {
            std::error_code ec;
            std::filesystem::remove_all(tmp, ec);
            if (code != 0) return notify("tar could not write " + dest + (e.empty() ? "" : ": " + e.substr(0, e.find('\n'))), 1);
            notify("Saved the debug state in " + dest + " (" + std::to_string(count) + " files)");
        });
    });
}

// "Show the threads by stack and their locks" (hungstacks.hpp): the paused
// program's threads grouped by the stacks they share, each one waiting for
// a mutex and the thread holding it, a cycle of them a deadlock.
void App::debug_threads_show() {
    if (!debugui_->dbg.debug_stopped()) return notify("The threads by stack: a program paused in the debugger (pause it where it hangs)", 1);
    debugui_->dbg.debug_all_threads([this](std::vector<HungThread> threads, const std::string& why) {
        if (!why.empty()) return notify("The threads: " + why, 1);
        docs_open("Threads", hung_markdown(threads, build_root()));
        const auto cycles = hung_cycles(threads);
        size_t waiting = 0;
        for (const HungThread& t : threads) waiting += hung_waits(t.frames);
        if (!cycles.empty()) return notify("Deadlock: " + std::to_string(cycles.front().size()) + " threads wait for mutexes each other holds", 1);
        notify(std::to_string(threads.size()) + (threads.size() == 1 ? " thread" : " threads") + (waiting ? ", " + std::to_string(waiting) + " waiting for a mutex" : std::string()));
    });
}

}  // namespace blit

// Terminals in the editor: a tab running a shell, here or on another
// machine through blit's agent, which moves among tabs and splits as a
// file's does (termtabs.hpp has what they show and are asked). Here: a
// terminal opened in a tab (a serial port's, a board's stream's in the
// terminals' split); what they have to say taken to the build, the
// Problems tab and the tabs (one whose shell ended closed); Ctrl+` and the
// terminals' split along the bottom, the one the build's output uses; the
// Python console's tab; keys, text and the mouse passed to the one they
// are for; and the find box, the clipboard, Cmd+click's places and the
// looks lent to them (Terms, their Host).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <functional>

#include "app.hpp"
#include "appdebug.hpp"
#include "appserial.hpp"
#include "apppython.hpp"
#include "apptcl.hpp"
#include "appforward.hpp"
#include "builds.hpp"
#include "buildscan.hpp"
#include "build.hpp"
#include "cmakeproj.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "matlab.hpp"
#include "linktab.hpp"
#include "notify.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "serialtab.hpp"
#include "termtabs.hpp"
#include "vim.hpp"

namespace blit {

struct App::Terms final : TermTabs::Host {
    App& app;
    TermTabs tabs;

    explicit Terms(App& a) : app(a), tabs(*this, *a.gpu_) {}

    TabLooks looks() override { return app.tab_looks(); }
    bool clipboard_set(const std::string& text) override {
        if (!app.win_) return false;
        SDL_SetClipboardText(text.c_str());
        return true;
    }
    bool clipboard_from_program(const std::string& text) override {
        if (!app.win_) return false;
        const std::string& how = app.cfg_.term_osc52;
        if (how == "off") return true;  // (nothing set)
        size_t chars = 0;
        for (const char c : text) chars += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
        const std::string size = std::to_string(chars) + (chars == 1 ? " character" : " characters");
        if (how == "ask") {
            app.notify_act("A program in the terminal wants to set the clipboard (" + size + ", terminal.osc52)", 1, "Allow", [text] { SDL_SetClipboardText(text.c_str()); });
            return true;
        }
        SDL_SetClipboardText(text.c_str());
        app.notify("A program in the terminal set the clipboard (" + size + "; terminal.osc52 says whether it may)");
        return true;
    }
    bool clipboard_get(std::string* text) override {
        if (!app.win_) return false;
        text->clear();
        if (char* c = SDL_GetClipboardText()) {
            *text = c;
            SDL_free(c);
        }
        return true;
    }
    u64 find_key(u64 doc) override { return app.find_open_ ? app.find_term_key(doc) : 0; }
    void find_lit(u64 doc, u64 first, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) override { app.find_term_lit(doc, first, rows, cols, alt, out); }
    void go_to(const std::string& path, u32 line, u32 col) override { app.go_to_place(path, line, col); }
    std::string map_path(const std::string& path) override { return app.path_mapped(path); }
    bool waves_open() override { return app.wave_any(); }
    bool go_to_time(const TextPlace& time) override { return app.wave_go_time(time); }
    void open_link(const std::string& uri, const std::string& dir) override { app.term_open_uri(uri, dir); }
    bool paste_ask(const TermView& v, const std::string& text) override {
        if (!app.cfg_.term_paste_confirm) return false;
        app.term_paste_ask(TermTabs::doc(v), text);
        return true;
    }
    void broadcast(const TermView& from, std::string_view bytes) override { app.term_broadcast_to(from, bytes); }
    size_t scrollback() override { return static_cast<size_t>(app.cfg_.term_scrollback); }
    int predict() override { return app.cfg_.term_predict == "off" ? 0 : app.cfg_.term_predict == "on" ? 2 : 1; }
};

App::Terms& App::terms() {
    if (!terms_) terms_ = std::make_shared<Terms>(*this);
    return *terms_;
}

// The split along the bottom where Ctrl+` shows the terminals and the
// build's output runs (below). Hidden, it is out of the arrangement but
// whole, here: its terminals keep running, and it comes back as it was.
struct App::TermDock {
    u64 id = 0;      // its pane (0: none made yet)
    u64 below = 0;   // the pane it is below, to go back below
    u64 back = 0;    // the pane the keyboard came from, to give it back to
    u64 term = 0;    // the terminal it last had the keyboard on
    std::unique_ptr<Pane> away;  // while hidden
    float room = 0.3f;           // its share of the height
    static void enter(App& a, bool fresh, const std::string& dir_given = {});
};

// ---------------------------------------------------------------- opening one

// A terminal in a new tab, in `dir` (the folder being worked in when none
// is given): a shell there, or on the machine that folder is on. A hint
// shows dimmed on its first line, above what the shell writes.
namespace {

// The folders of the programs blit finds by itself where they are
// installed, though the PATH has not got them (MATLAB in /Applications,
// Vivado in /tools/Xilinx): after the PATH of a task or a run on this
// machine, so that what blit finds for its own features a task finds too.
// Looked for once (a few folders read).
const std::vector<std::string>& known_tool_dirs() {
    static const std::vector<std::string> dirs = [] {
        std::vector<std::string> out;
        auto add = [&](const std::string& program) {
            const size_t slash = program.rfind('/');
            if (slash != std::string::npos && slash > 0) out.push_back(program.substr(0, slash));
        };
        add(matlab_program());
        add(vivado_installed({}));
        return out;
    }();
    return dirs;
}

}  // namespace

// What a new terminal's shell is given besides what its login shell sets,
// each later one over those before (each turned off by its setting): the
// project's environment (its .blit/env, direnv's .envrc, mise's), the
// active CMake configuration's preset's "environment", the folder's .env
// file, and the run configuration the Run button runs (its env, with its
// envFile and the environment chosen). The venv is activated after (below).
std::vector<std::string> App::term_env(const std::string& dir) {
    std::vector<std::string> env;
    auto put = [&](const std::vector<std::string>& more) {
        for (const std::string& e : more) {
            const size_t eq = e.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            std::erase_if(env, [&](const std::string& had) { return had.size() > eq && had[eq] == '=' && had.compare(0, eq, e, 0, eq) == 0; });
            env.push_back(e);
        }
    };
    if (cfg_.term_env_project) put(project_env(dir, 0).vars);
    const std::string* rootp = panel_root();
    const std::string root = rootp && (dir == *rootp || dir.starts_with(*rootp + "/")) ? *rootp : dir;
    if (!is_remote(root)) {  // (another machine's files are not read for a shell to start: a round trip each)
        if (cfg_.term_env_preset)
            if (const std::string preset = cmake_preset_of_dir(root, cmake_active(root)); !preset.empty()) put(cmake_preset_env(root, preset));
        if (std::string text; cfg_.term_env_file && fs_kind(root + "/.env") == 1 && fs_read(root + "/.env", &text, 1u << 20)) put(dotenv_parse(text, env));
    }
    if (cfg_.term_env_run)
        if (const BuildTask* rc = run_config(); rc && rootp && root == *rootp) put(rc->env);
    return env;
}

u64 App::term_open(const std::string& dir_given, const std::string& command, const std::string& title, std::string_view hint, bool console,
                   std::shared_ptr<const BuildMatchers> matchers, const CrashOptions* crash) {
    const std::string* root = panel_root();
    TermTabs::Start s;
    s.dir = !dir_given.empty() ? dir_given : root ? *root : default_workdir();
    s.command = command;
    s.title = title;
    s.hint = hint;
    s.console = console;
    s.matchers = std::move(matchers);
    s.crash = crash;
    s.integrate = cfg_.term_integration;
    s.shell_dir = cache_dir() + "/shell";
    s.env = command.empty() && !console ? term_env(s.dir) : project_env(s.dir, 0).vars;  // (as it has come: asked now if it has not been, for the next)
    if (command.empty() && !console) ide_term_env(s.dir, &s.env);  // (a shell's: `claude` run in it finds blit: appide.cpp)
    if (!command.empty() && !is_remote(s.dir)) s.path_after = known_tool_dirs();  // (a task's, a run's: the programs blit finds by itself found by it too)
    if (!command.empty() && !console) tcl().warm(s.dir, command, &s.path_before, &s.env);  // (a Vivado build in the Tcl console's session: apptcl.cpp)
    // A shell in a project with a venv: activated once its own files have
    // been read (blit's shell integration, at its first prompt), as
    // `source .venv/bin/activate` would (python.activate).
    if (command.empty() && !console && cfg_.python_activate)
        if (const std::optional<PyFound> py = python().known(s.dir); py && (py->from == ".venv" || py->from == "venv" || py->from == "uv")) {
            const std::string venv = py->root + "/" + (py->from == "venv" ? "venv" : ".venv");
            std::string host, there;
            if (fs_kind(venv + "/bin") == 2 || is_remote(venv)) s.env.push_back("BLIT_VENV=" + (split_remote(venv, &host, &there) ? there : venv));
        }
    // A task's or a run's in such a project: VIRTUAL_ENV the project's venv,
    // as activating it would set, so that CMake's FindPython (which looks
    // there first) builds a pybind11 module for the project's Python, not
    // the system's (its .so then not one the project's Python can load).
    if (!command.empty() && !console && cfg_.python_activate)
        if (const std::optional<PyFound> py = python().known(s.dir); py && (py->from == ".venv" || py->from == "venv" || py->from == "uv")) {
            const std::string venv = py->root + "/" + (py->from == "venv" ? "venv" : ".venv");
            std::string host, there;
            if (!is_remote(venv) ? fs_kind(venv + "/bin") == 2 : true) s.env.push_back("VIRTUAL_ENV=" + (split_remote(venv, &host, &there) ? there : venv));
        }
    // The tab's own size from the start, the pane it goes into placed: a
    // program that writes at once (a flash's progress bars, drawn in place
    // to the width it is told) is not drawn at one size and wrapped again
    // at another. 80x24 only where the pane has no room yet.
    place_panes(px_w_, px_h_);
    {
        const int cw = text_cw(), ch = text_ch();
        const int top = std::min(pane_->y0 + tabs_px(), pane_->y1);  // (a terminal's tab has no crumbs)
        TermTabs::grid(pane_->x1 - pane_->x0, pane_->y1 - top, cw, ch, &s.cols, &s.rows);
    }
    std::string err;
    std::shared_ptr<TermView> v = terms().tabs.open(s, &err);
    if (!v) {
        tell(SDL_MESSAGEBOX_ERROR, ("Cannot start a terminal: " + err).c_str());
        return 0;
    }
    std::string host, there;
    const bool remote = split_remote(s.dir, &host, &there);
    const size_t at = std::min(pane_->tab + 1, pane_->docs.size());  // (after the tab in front; first in a split with none yet)
    Doc* d = add_doc(at);
    d->title = !title.empty() ? (remote ? title + " (" + host + ")" : title) : remote ? "Terminal: " + host : "Terminal";  // (a build's there names its machine)
    d->read_only = true;  // (its text is the program's: saving it is no saving)
    TermTabs::set_doc(*v, d->id);
    d->term = std::move(v);
    tab_show(at);
    panel_focus(false);
    dirty_ = true;
    return d->id;
}

// A monitor's tab (a serial port's, a board's stream's) in the terminals'
// split; the keyboard on it if `focus`.
u64 App::term_put_monitor(std::shared_ptr<TermView> v, const std::string& title, bool focus) {
    Pane* const from = pane_;
    Pane* into = dock_show(from);
    if (!into) into = from;
    if (into != from && from != dock_pane()) term_dock().back = from->id;
    pane_ = into;
    const size_t at = std::min(into->tab + 1, into->docs.size());
    Doc* d = add_doc(at);
    d->title = title;
    d->read_only = true;
    TermTabs::set_doc(*v, d->id);
    d->term = std::move(v);
    tab_show(at);
    pane_ = from;
    if (focus) focus_pane(into);
    panel_focus(false);
    if (into == dock_pane()) term_dock().term = d->id;
    dirty_ = true;
    return d->id;
}

// A serial monitor's tab (serialtab.hpp), in the terminals' split with the
// keyboard on it: the device on the port, at that speed and framing, Return
// sending `ret`; its crash dumps decoded as `crash` says.
u64 App::term_open_serial(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash) {
    const std::string* root = panel_root();
    std::shared_ptr<TermView> v = terms().tabs.open_serial(root ? *root : default_workdir(), id, cfg, ret, crash);
    const std::string title = TermTabs::serial(*v)->title();
    return term_put_monitor(std::move(v), title, true);
}

std::shared_ptr<SerialTab> App::term_serial(const Doc& d) { return d.term ? TermTabs::serial(*d.term) : nullptr; }

// A board's stream's tab (linktab.hpp): an RTT channel, its semihosting
// output, in the terminals' split; its crash dumps decoded as a serial
// tab's are. The keyboard stays where it is unless `focus`.
u64 App::term_open_link(LinkSpec spec, const CrashOptions& crash, bool focus) {
    const std::string* root = panel_root();
    SerialReturn ret = SerialReturn::kLF;  // (RTT shells, as SEGGER's and probe-rs's prompts, take LF)
    serial_return_parse(cfg_.rtt_line_end, &ret);
    std::shared_ptr<TermView> v = terms().tabs.open_link(root ? *root : default_workdir(), std::move(spec), ret, crash);
    const std::string title = TermTabs::link(*v)->title();
    return term_put_monitor(std::move(v), title, focus);
}

std::shared_ptr<LinkTab> App::term_link(const Doc& d) { return d.term ? TermTabs::link(*d.term) : nullptr; }

std::shared_ptr<StreamTab> App::term_stream(const Doc& d) { return d.term ? TermTabs::stream(*d.term) : nullptr; }

// Every board stream's tab, hidden ones too.
std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> App::term_links() {
    std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> out;
    auto look = [&](const Pane& p) {
        for (const std::shared_ptr<Doc>& d : p.docs)
            if (d->term)
                if (std::shared_ptr<LinkTab> l = TermTabs::link(*d->term)) out.emplace_back(d.get(), std::move(l));
    };
    for (const std::unique_ptr<Pane>& p : panes_) look(*p);
    if (dock_ && dock_->away) look(*dock_->away);
    return out;
}

// Every serial monitor's tab, hidden ones too.
std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> App::term_serials() {
    std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> out;
    auto look = [&](const Pane& p) {
        for (const std::shared_ptr<Doc>& d : p.docs)
            if (d->term)
                if (std::shared_ptr<SerialTab> s = TermTabs::serial(*d->term)) out.emplace_back(d.get(), std::move(s));
    };
    for (const std::unique_ptr<Pane>& p : panes_) look(*p);
    if (dock_ && dock_->away) look(*dock_->away);
    return out;
}

// A serial tab with work under way off the main thread that ends: line
// changes, speeds or breaks asked for and not yet done, or what came of
// them not yet said (App::busy_now, what the tests' settle waits for).
bool App::serial_lines_busy() const {
    auto busy = [](const Pane& p) {
        for (const std::shared_ptr<Doc>& d : p.docs)
            if (d->term)
                if (const std::shared_ptr<SerialTab> s = TermTabs::serial(*d->term); s && s->busy()) return true;
        return false;
    };
    for (const std::unique_ptr<Pane>& p : panes_)
        if (busy(*p)) return true;
    return dock_ && dock_->away && busy(*dock_->away);
}

// Bytes to a terminal's program (a serial tab's device: a file sent to it),
// as typing goes: what it takes now, the rest as it can.
void App::term_send(const Doc& d, std::string_view bytes) {
    if (d.term) terms().tabs.send(*d.term, bytes);
}

// What the terminals have to say: their tabs draw again; a command's
// problems, results and end go to the build, a monitor's news and crashes
// to the bottom line and the Problems tab; one whose shell has ended goes
// (or says how it ended, if that was not well). The terminals of the
// hidden split too. The window is drawn again only when something on show
// changed: a terminal in front of a split that wrote, a tab's name, the
// build's news, a tab gone. Output in a tab behind another, or in the hidden
// split, draws nothing (a dev server, a log followed, a long build behind
// would otherwise draw every frame the display has).
void App::term_sync() {
    bool shown = false;
    for (size_t k = 0; k <= panes_.size(); ++k) {
        Pane* const p = k < panes_.size() ? panes_[k].get() : dock_ ? dock_->away.get() : nullptr;  // (the hidden one last)
        if (!p) continue;
        for (size_t i = 0; i < p->docs.size(); ++i) {
            Doc& d = *p->docs[i];
            if (!d.term) continue;
            TermView& v = *d.term;
            TermTabs::News n = terms().tabs.sync(v);
            if (n.output && k < panes_.size() && p->doc == &d) {  // (on show: term_layout's)
                shown = true;
                if (AppWindow* w = p->win ? window_of(p->win) : nullptr) w->dirty = true;
            }
            if (!n.notes.empty() || !n.printed.empty() || !n.notices.empty() || !n.found.empty() || n.found_new || !n.results.empty() || n.outcome ||
                n.progress || n.ended || (!n.title.empty() && n.title != d.title))
                shown = true;
            // A program's notifications: the system's, while blit is behind
            // another window (terminal.notify), else the bottom line.
            for (auto& [title, body] : n.notes) {
                const std::string head = title.empty() ? d.title : title;
                if (!front_ && cfg_.term_notify && notify_missing().empty()) system_notify(head, body, d.id);  // (a click on it: this terminal)
                else notify(body.empty() ? head : head + ": " + body);
            }
            if (!n.printed.empty()) forwards().ports_printed(TermTabs::host(v), std::move(n.printed));  // (there: addresses its programs printed, offered)
            if (n.sanitizer)  // (a sanitizer's report in a shell's output: its stacks offered as problems)
                notify_act("A sanitizer's report in " + d.title, 0, "Read it as problems", [this, id = d.id] { term_report_problems(id); });
            if (n.follow) {  // (a follow-file tab's: the problems in its lines under its name in the Problems tab; its end said, its tab kept)
                if (n.found_new) builds().build_crashes(d.id, d.title, std::move(n.found));
                if (n.ended && !d.term_closed) {
                    d.term_closed = true;
                    terms().tabs.say_ended(v, n.status, {});
                }
                continue;
            }
            if (n.monitor) {  // (a serial monitor's, a board's stream's: named for its port and speed, what its reader has to say, and the crashes it found)
                for (auto& [text, level] : n.notices) notify(text, level);
                if (d.title != n.title) {
                    d.title = std::move(n.title);
                    builds().build_crashes(d.id, d.title, {});
                }
                if (n.found_new) builds().build_crashes(d.id, d.title, std::move(n.found));
                serial_mon().plot_news(d);
                continue;
            }
            if (!n.found.empty()) build_found(d.id, std::move(n.found));
            if (!n.results.empty() || n.outcome) build_outcome(d.id, std::move(n.results), n.outcome ? &*n.outcome : nullptr);
            if (n.progress) builds().build_progress(d.id, *n.progress);
            if (!n.title.empty() && d.title != n.title) d.title = n.title;
            if (!n.ended || d.term_closed) continue;
            d.term_closed = true;
            if (const auto then = term_ended_.find(d.id); then != term_ended_.end()) {  // (one asked to be told: rr's recording, offered for replay)
                std::function<void(int)> fn = std::move(then->second);
                term_ended_.erase(then);
                fn(n.lost ? -1 : n.status);
            }
            if (TermTabs::keep(v)) {  // (a build's: how it went, and the time it took; one that never started has said why)
                // (A flash whose board went to run what was written before
                // the tool's last question, which the tool calls a failure:
                // done, its exit code said.)
                const int status = n.status > 0 && n.missing.empty() && !n.lost && build_left(d.id) ? 0 : n.status;
                terms().tabs.say_ended(v, status, n.missing);
                build_ended(d.id, status, n.missing);
                continue;
            }
            if (n.status == 0) {  // (exit: the tab goes, as a terminal window would)
                if (dock_ && p == dock_->away.get()) {  // (hidden: and the split, with its last)
                    forget_doc(p->docs[i].get());
                    const bool front = p->docs[i].get() == p->doc;
                    p->docs.erase(p->docs.begin() + static_cast<std::ptrdiff_t>(i));
                    if (p->docs.empty()) {
                        dock_->away.reset();
                    } else {
                        if (front) p->tab = std::min(i, p->docs.size() - 1);
                        else if (i < p->tab) --p->tab;
                        p->doc = p->docs[p->tab].get();
                    }
                    dirty_ = true;
                    return term_sync();
                }
                Pane* const focused = pane_;
                pane_ = p;
                tab_close(i, true);
                bool still = false;
                for (const std::unique_ptr<Pane>& q : panes_) still |= q.get() == focused;
                pane_ = still ? focused : panes_.front().get();
                dirty_ = true;
                return term_sync();  // (the tabs moved: from the start)
            }
            terms().tabs.say_ended(v, n.status, n.missing);  // (why, if it never started, is on the screen already)
        }
    }
    if (shown) dirty_ = true;
}

// ---------------------------------------------------------------- the terminals' split

namespace {


}  // namespace

App::TermDock& App::term_dock() {
    if (!dock_) dock_ = std::make_shared<TermDock>();
    return *dock_;
}

bool App::dock_hidden() const { return dock_ && dock_->away; }

Pane* App::dock_pane() const {
    if (!dock_ || !dock_->id || panes_.size() < 2) return nullptr;  // (the only split left is not along the bottom of anything)
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == dock_->id) return p.get();
    return nullptr;
}

// The split a file or a view opened now goes into: the one in front, but
// for the terminals' split, whose rows are few: the split the keyboard came
// from, else the one it is below, else another.
Pane* App::open_target() {
    Pane* const d = dock_pane();
    if (!d || pane_ != d) return pane_;
    for (const u64 id : {dock_->back, dock_->below})
        for (const std::unique_ptr<Pane>& p : panes_)
            if (id && p->id == id && p.get() != d) return p.get();
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p.get() != d) return p.get();
    return pane_;
}

Pane* App::dock_show(Pane* above) {
    TermDock& k = term_dock();
    if (Pane* p = dock_pane()) return p;
    Pane* below = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == k.below) below = p.get();
    if (!below) below = above ? above : pane_;
    // (Along the bottom of the window, under every split, as the manual
    // has it: not in the corner of the split that had the keyboard.)
    const bool under_all = split_ && !split_->pane;
    if (k.away) {
        Pane* const p = k.away.get();
        if (under_all) {
            if (!pane_under_all(&k.away)) return nullptr;
            split_room(p, k.room);
        } else if (!put_pane(k.away, below, kEdgeBottom, k.room)) {
            return nullptr;
        }
        k.below = below->id;
        return p;
    }
    // (Its height: terminal.split_height, a share of the space, or a number of rows and its tabs' strip.)
    const double want = cfg_.term_split_height, space = under_all ? static_cast<double>(px_h_) : below->y1 - below->y0;
    const float room = want < 1 ? static_cast<float>(want) : space > 0 ? static_cast<float>((want + 2) * font_->cell_h() / space) : 0.3f;
    Pane* const p = under_all ? pane_under_all(nullptr) : split_pane(below, kEdgeBottom);  // (with no tabs yet: the caller gives it one)
    if (!p) return nullptr;
    split_room(p, room);
    k.id = p->id;
    k.below = below->id;
    return p;
}

// Out of the way, with what runs in it; the keyboard goes back to the split
// it came from. (A file's tab dragged into it stays on show, above.)
void App::dock_hide() {
    TermDock& k = term_dock();
    Pane* p = dock_pane();
    if (!p) return;
    Pane *back = nullptr, *above = nullptr, *other = nullptr;
    for (const std::unique_ptr<Pane>& q : panes_) {
        if (q.get() == p) continue;
        if (!other) other = q.get();
        if (q->id == k.back) back = q.get();
        if (q->id == k.below) above = q.get();
    }
    if (!above) above = back ? back : other;
    for (size_t i = p->docs.size(); i-- > 0 && above;) {
        if (p->docs[i]->term || debug().console_doc(*p->docs[i])) continue;  // (the debug console is the split's own too)
        const bool last = p->docs.size() == 1;
        move_doc(p, i, above, above->docs.size());
        if (last) {  // (and the split went with it)
            p = nullptr;
            break;
        }
    }
    if (p) k.away = take_pane(p, &k.room);
    if (back) focus_pane(back);
    dirty_ = true;
}

// The split on show with the keyboard on a terminal there: a new one
// (fresh), else the one it last had the keyboard on, else a shell there,
// else a new one. A new one starts in `dir_given`, when there is one.
void App::TermDock::enter(App& a, bool fresh, const std::string& dir_given) {
    TermDock& k = a.term_dock();
    Pane* const from = a.pane_;
    const bool from_dock = from == a.dock_pane();
    const std::string* root = a.panel_root();
    const std::string dir = !dir_given.empty() ? dir_given : root ? *root : a.default_workdir();  // (the folder being worked in: found from the split with the keyboard)
    Pane* const p = a.dock_show(from);
    if (!p) {  // (no room for another split: a terminal tab here)
        a.term_open(dir_given);
        return;
    }
    if (!from_dock) k.back = from->id;
    size_t at = SIZE_MAX;
    if (!fresh) {
        for (size_t i = 0; i < p->docs.size(); ++i) {
            const Doc& d = *p->docs[i];
            if (d.id == k.term && d.term && (TermTabs::keep(*d.term) || !TermTabs::ended(*d.term))) at = i;
        }
        for (size_t i = p->docs.size(); at == SIZE_MAX && i-- > 0;) {
            const Doc& d = *p->docs[i];
            if (d.term && !TermTabs::keep(*d.term) && !TermTabs::ended(*d.term)) at = i;
        }
    }
    a.pane_ = p;
    // (Its hint: the key that hides it again, as the command has it now, in
    // the Mac's symbols there and in words elsewhere.)
    const std::string back = a.command_keys_now("Show or hide the terminal");
    const std::string hint = back.empty() ? std::string() : back + " back to the file";
    const bool opened = at != SIZE_MAX ? (a.tab_show(at), true) : a.term_open(dir, {}, {}, hint) != 0;
    a.pane_ = from;
    if (!opened && p->docs.empty()) {  // (it could not start, and said why)
        a.remove_pane(p);
        return;
    }
    a.focus_pane(p);
    a.panel_focus(false);
    k.term = p->doc ? p->doc->id : 0;
    a.dirty_ = true;
}

// Ctrl+`: the terminal with the keyboard; from there, the text again.
// The strip's Terminal button: the terminals' split on show, its terminal in front.
void App::dock_terminal() { TermDock::enter(*this, false); }

// What the bottom panel has in front: 0 nothing (hidden), 1 a terminal (or
// anything else), 2 a board's serial monitor, 3 the debug console.
int App::dock_tool() {
    Pane* const p = dock_pane();
    if (!p || !p->doc) return 0;
    if (debug().console_doc(*p->doc)) return 3;
    for (const auto& [doc, tab] : term_serials())
        if (doc && doc->id == p->doc->id) return 2;
    return 1;
}

void App::term_toggle() {
    Pane* const p = dock_pane();
    // (Back to the file from a terminal; from another of the split's tabs,
    // the debug console, a terminal: what is typed next is the shell's.)
    if (p && p == pane_ && !panel_has_keyboard() && !find_open_ && p->doc && p->doc->term && !debug().console_doc(*p->doc)) {
        term_dock().term = p->doc->id;
        dock_hide();
        return;
    }
    TermDock::enter(*this, false);
}

// Ctrl+Shift+`: another terminal there.
void App::term_new() { TermDock::enter(*this, true); }

// "New terminal on this machine": another there, here whatever machine the
// folder is on, in the folder here opened last (else the home folder).
void App::term_new_here() {
    std::string dir = recent_local_folder();
    if (dir.empty()) {
        const char* home = SDL_getenv("HOME");
        dir = home && *home ? home : "/";
    }
    TermDock::enter(*this, true, dir);
}

// ---------------------------------------------------------------- the Python console

// That Python as a message names it: a venv's by its path in the folder.
std::string App::python_named(const std::string& python, const std::string& root) {
    std::string py = python;
    if (py.size() > 2 && py.front() == '\'' && py.back() == '\'') py = py.substr(1, py.size() - 2);
    std::string host, there;  // (in a folder on another machine: by its path there too)
    if (py.starts_with(root + "/")) py.erase(0, root.size() + 1);
    else if (split_remote(root, &host, &there) && py.starts_with(there + "/")) py.erase(0, there.size() + 1);
    return py;
}

// The Python console's tab: brought into view in the terminals' split
// (started there, the first time, with the folder's Python); the keyboard
// on it if `keyboard`. Its terminal, or null if it could not start.
namespace {

// python.autoreload in the Python console: a PYTHONSTARTUP file that runs
// the user's own first, then hears each statement typed being compiled
// (an audit hook: "<python-input-N>" at Python's own prompt from 3.13,
// "<stdin>" before it) and, first, imports again the modules from the
// console's folder that changed on disk since (importlib.reload, as
// IPython's %autoreload 2 does), as a notebook's kernel does before a cell.
constexpr std::string_view kAutoreload = R"PY(
def _blit_autoreload():
    import importlib, os, sys
    base = os.getcwd() + os.sep
    seen = {}
    busy = [False]
    basic = sys.version_info < (3, 13) or bool(os.environ.get("PYTHON_BASIC_REPL"))

    def scan(reload):
        for name, m in list(sys.modules.items()):
            f = getattr(m, "__file__", None)
            if not f or not f.endswith(".py"):
                continue
            f = os.path.abspath(f)
            if not f.startswith(base) or "site-packages" in f or os.sep + ".venv" + os.sep in f:
                continue
            try:
                t = os.stat(f).st_mtime_ns
            except OSError:
                continue
            was = seen.get(f)
            seen[f] = t
            if reload and was is not None and was != t:
                try:
                    importlib.reload(m)
                except Exception as e:
                    sys.stderr.write("autoreload of %s: %s: %s\n" % (name, type(e).__name__, e))

    def hook(event, args):
        if event != "compile" or busy[0] or len(args) < 2 or not isinstance(args[1], str):
            return
        if not (args[1].startswith("<python-input-") or (basic and args[1] == "<stdin>")):
            return
        busy[0] = True
        try:
            scan(True)
        finally:
            busy[0] = False

    scan(False)
    sys.addaudithook(hook)


_blit_autoreload()
del _blit_autoreload
)PY";

// The console's command with python.autoreload (here, not on another
// machine): IPython's own %autoreload 2; else the startup file above,
// written to blit's cache with the user's PYTHONSTARTUP run first.
std::string autoreload_console(bool on, const std::string& console, const std::string& root) {
    if (!on || is_remote(root) || console.empty()) return console;
    if (console.find("ipython") != std::string::npos) return console + " --ext=autoreload '--InteractiveShellApp.exec_lines=[\"%autoreload 2\"]'";
    const std::string dir = cache_dir();
    if (dir.empty()) return console;
    std::string text = "# blit's Python console: python.autoreload (written by blit, again as each console starts).\n";
    if (const char* own = SDL_getenv("PYTHONSTARTUP"); own && *own) {
        std::string q;
        for (const char c : std::string_view(own)) q += c == '\\' || c == '\'' ? std::string("\\") + c : std::string(1, c);
        text += "import os as _o\nif _o.path.isfile('" + q + "'):\n    exec(compile(open('" + q + "').read(), '" + q + "', 'exec'))\ndel _o\n";
    }
    text += kAutoreload;
    std::string err;
    const std::string path = dir + "/python-console-startup.py";
    if (!fs_mkdirs(dir, &err) || !fs_write(path, text, &err)) return console;
    return "env PYTHONSTARTUP=" + sh_word(path) + " " + console;
}

}  // namespace

TermView* App::py_console(bool keyboard) {
    Pane* const editing = pane_;
    for (size_t k = 0; k <= panes_.size(); ++k) {
        Pane* const p = k < panes_.size() ? panes_[k].get() : nullptr;
        for (size_t i = 0; p && i < p->docs.size(); ++i) {
            Doc& d = *p->docs[i];
            if (!d.term || !TermTabs::python(*d.term) || TermTabs::ended(*d.term)) continue;
            pane_ = p;
            tab_show(i);
            pane_ = editing;
            if (keyboard) focus_pane(p);
            dirty_ = true;
            return d.term.get();
        }
    }
    // (In the hidden split: it comes back, with the console in front.)
    if (dock_ && dock_->away)
        for (const std::shared_ptr<Doc>& d : dock_->away->docs)
            if (d->term && TermTabs::python(*d->term) && !TermTabs::ended(*d->term)) {
                dock_show(editing);
                return py_console(keyboard);
            }
    // The project's Python (the subproject's of the Python file in front, if
    // it is in one), started in its folder; once it is known, if it is not yet.
    const std::string* root = panel_root();
    std::string dir = root ? *root : default_workdir();
    if (const std::string& p = editing->doc->ed.path; !editing->doc->term && (p.ends_with(".py") || p.ends_with(".pyi")))
        if (const std::string near = parent_of(is_remote(p) ? p : full_path(p)); near.starts_with(dir + "/")) dir = near;
    const std::optional<PyFound> py = python().known(dir);
    if (!py) {
        python().when(dir, [this, keyboard] {
            TermView* v = py_console(keyboard);
            if (!v || py_code_.empty()) return;
            terms().tabs.python_code(*v, std::exchange(py_code_, {}));
        });
        return nullptr;
    }
    Pane* into = dock_show(editing);
    if (!into) into = editing;
    pane_ = into;
    const u64 doc = term_open(py->root, autoreload_console(cfg_.python_autoreload, py->console, py->root), "Python", {}, true);
    if (!doc && into->docs.empty() && into != editing) remove_pane(into);
    pane_ = editing;
    Doc* d = doc ? find_doc(doc) : nullptr;
    if (!d) return nullptr;
    if (keyboard) {
        Pane* p = nullptr;
        find_doc(doc, &p);
        if (p) focus_pane(p);
    }
    dirty_ = true;
    return d->term.get();
}

// Code to the console, as a paste (Python's own prompt, from 3.13, and
// IPython take one whole, indented as it is), and run. Kept until the
// console can take a paste, for a while after it starts.
void App::py_send(std::string code) {
    while (!code.empty() && (code.back() == '\n' || code.back() == '\r' || code.back() == ' ' || code.back() == '\t')) code.pop_back();
    TermView* v = py_console(false);
    if (!v) {  // (the project's Python not known yet: sent once the console has started with it)
        if (!code.empty()) py_code_ += (py_code_.empty() ? "" : "\n") + code;
        return;
    }
    if (code.empty()) return;
    terms().tabs.python_code(*v, code);
}

// The top-level Python statement a line (from 0) is in, as lines [first,
// last]: from the line that starts it (at the left edge, outside brackets,
// strings and a line ended by a backslash; a decorator's line its def's
// start; elif, else, except and finally their if's or try's) to the line
// before the next one that does, blank lines and comments after it left
// off. False: the line is in none (a blank line or a comment between them).
static bool python_statement(const std::vector<std::string_view>& lines, size_t at, size_t* first, size_t* last) {
    std::vector<bool> starts(lines.size(), false);
    int depth = 0;
    bool cont = false;  // (the line before ended with a backslash)
    char quote = 0;     // (in a triple-quoted string: its quote)
    bool deco = false;  // (the statement started is a decorator's)
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        const size_t ind = l.find_first_not_of(" \t");
        const bool blank = ind == std::string_view::npos || l[ind] == '#';
        if (depth == 0 && !cont && !quote && !blank && ind == 0) {
            auto word = [&](std::string_view w) { return l.starts_with(w) && (l.size() == w.size() || !(std::isalnum(static_cast<unsigned char>(l[w.size()])) || l[w.size()] == '_')); };
            const bool joined = word("elif") || word("else") || word("except") || word("finally") || word("case");
            if (!joined && !deco) starts[i] = true;
            deco = l.starts_with('@') || (deco && joined);
        }
        // (Brackets and strings: what the line leaves open.)
        cont = false;
        for (size_t k = 0; k < l.size(); ++k) {
            const char c = l[k];
            if (quote) {
                if (c == '\\') ++k;
                else if (c == quote && l.substr(k, 3) == std::string(3, quote)) quote = 0, k += 2;
                continue;
            }
            if (c == '#') break;
            if ((c == '"' || c == '\'') && l.substr(k, 3) == std::string(3, c)) {
                quote = c, k += 2;
            } else if (c == '"' || c == '\'') {  // (a string on the line)
                for (++k; k < l.size() && l[k] != c; ++k)
                    if (l[k] == '\\') ++k;
            } else if (c == '(' || c == '[' || c == '{') {
                ++depth;
            } else if ((c == ')' || c == ']' || c == '}') && depth > 0) {
                --depth;
            } else if (c == '\\' && k + 1 == l.size()) {
                cont = true;
            }
        }
    }
    size_t s = at + 1;
    while (s > 0 && !starts[s - 1]) --s;
    if (s == 0) return false;
    --s;
    size_t e = s + 1;
    while (e < lines.size() && !starts[e]) ++e;
    while (e > s + 1) {  // (blank lines and comments after it: not its)
        const std::string_view l = lines[e - 1];
        const size_t ind = l.find_first_not_of(" \t");
        if (ind != std::string_view::npos && l[ind] != '#') break;
        --e;
    }
    if (at >= e) return false;  // (after it: between statements)
    *first = s, *last = e - 1;
    return true;
}

// The lines selected (or, in Python, the top-level statement the cursor's
// line is in, else that line; and the cursor to the next) to the Python
// console.
void App::py_send_lines() {
    Editor& ed = pane_->doc->ed;
    if (pane_->doc->term || pane_->doc->read_only) return;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    const bool chosen = cfg_.modal ? vim_selection(&lo, &hi) : ed.has_selection();
    if (!chosen) {
        u64 line = ed.buf.line_of(ed.cursor());
        // (On a blank line: the next statement's, as Shift+Enter in a cell would.)
        auto blank = [&](u64 l) { const std::string t = ed.buf.text(ed.buf.line_start(l), ed.line_end(l) - ed.buf.line_start(l)); return t.find_first_not_of(" \t\r") == std::string::npos; };
        while (line + 1 < ed.buf.line_count() && blank(line)) ++line;
        if (blank(line)) return notify("Nothing to send here: the lines after the cursor are blank");
        u64 end = line;
        const Doc& d = *pane_->doc;
        if (d.lang == "python" || d.ed.path.ends_with(".py")) {  // (the statement it is in, whole: a def, a loop, a call over lines)
            const std::string text = ed.buf.text(0, ed.buf.size());
            std::vector<std::string_view> lines;
            for (size_t at = 0; at <= text.size();) {
                size_t nl = text.find('\n', at);
                if (nl == std::string::npos) nl = text.size();
                lines.push_back(std::string_view(text).substr(at, nl - at));
                at = nl + 1;
            }
            if (size_t a = 0, b = 0; python_statement(lines, static_cast<size_t>(line), &a, &b)) line = a, end = b;
        }
        lo = ed.buf.line_start(line), hi = ed.line_end(end);
        u64 next = end + 1;
        while (next < ed.buf.line_count() && ed.line_end(next) == ed.buf.line_start(next)) ++next;  // (to the next statement, past blank lines)
        if (next < ed.buf.line_count()) {
            ed.move_to(ed.buf.line_start(next), false);
            scroll_to_cursor();
        }
    }
    py_send(ed.buf.text(lo, hi - lo));
}

// ---------------------------------------------------------------- what runs in one

// The tests: the program in the foreground of the terminal in front (the
// one its keys go to, past its shell) is `text` (its words begin so): a
// Ctrl+C typed then is that program's, not the shell's still starting it.
bool App::term_wait_front(const std::string& text) {
    if (!pane_->doc->term) return false;
    const std::shared_ptr<TermView> v = pane_->doc->term;
    return settle_until(
        [&] {
            std::string what;
            return TermTabs::busy_with(*v, &what) && what.starts_with(text);
        },
        10'000);
}

// Closing a terminal whose program still runs ends it: asked first.
bool App::term_may_close(size_t i) {
    if (i >= pane_->docs.size() || !pane_->docs[i]->term) return true;
    std::string what;
    if (!TermTabs::busy_with(*pane_->docs[i]->term, &what)) return true;
    tab_show(i);  // what the question is about
    return confirm((what.empty() ? std::string("A program") : "'" + what + "'") + " is still running in this terminal. Close it?", "Close");
}

size_t App::term_busy_count() {
    size_t n = 0;
    std::string what;
    auto count = [&](const Pane& p) {
        for (const std::shared_ptr<Doc>& d : p.docs)  // (one an agent keeps running there is asked about apart: remote_quit_jobs)
            if (d->term && !TermTabs::lasting(*d->term) && TermTabs::busy_with(*d->term, &what)) ++n;
    };
    for (const std::unique_ptr<Pane>& p : panes_) count(*p);
    if (dock_ && dock_->away) count(*dock_->away);
    return n;
}

// ---------------------------------------------------------------- drawing, keys, the mouse

// The terminal tab in front of each split drawn over its text area.
void App::term_layout(FrameDesc& fd) {
    std::vector<TermTabs::Placed> on_show;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->term)
            on_show.push_back({pane->doc->term.get(), pane->x0, pane->text_y, pane->x1 - pane->x0, pane->y1 - pane->text_y, pane.get() == pane_ && !find_open_ && !panel_has_keyboard() && front_, pane->font});
    if (pane_->doc && pane_->doc->term && !TermTabs::keep(*pane_->doc->term) && !TermTabs::follow(*pane_->doc->term)) term_last_ = pane_->doc->id;  // (where sent lines go)
    if (!on_show.empty()) terms().tabs.layout(on_show, fd);
    // (A screen held mid-change, synchronized output: drawn by then all the same.)
    if (const u64 held = on_show.empty() ? 0 : terms().tabs.held_until()) term_guess_due_ns_ = term_guess_due_ns_ ? std::min(term_guess_due_ns_, held) : held;
}

// The terminals in front of their splits.
std::vector<TermView*> App::term_views() const {
    std::vector<TermView*> out;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->term) out.push_back(pane->doc->term.get());
    return out;
}

bool App::term_key(const SDL_KeyboardEvent& k) {
    if (!pane_->doc->term) return false;
    switch (terms().tabs.key(*pane_->doc->term, k, command_sending_)) {
        case TermTabs::Key::kNotMine: return false;
        case TermTabs::Key::kTook: return true;
        case TermTabs::Key::kChanged: dirty_ = true; return true;
        case TermTabs::Key::kTookKey: term_drop_text_ = true; return true;
    }
    return false;
}

bool App::term_text(const char* text) {
    if (term_drop_text_) {  // (a key the terminal took as itself, or Ctrl+`: its text is not typed, wherever the keyboard went)
        term_drop_text_ = false;
        return true;
    }
    if (!pane_->doc->term) return false;
    if (terms().tabs.text(*pane_->doc->term, text)) dirty_ = true;
    if (TermTabs::guessing(*pane_->doc->term)) term_guess_due_ns_ = now_ns() + 1'600'000'000ull;  // (a frame then: guesses with no echo go)
    return true;
}

int App::term_guess_wait_ms() const {
    if (!term_guess_due_ns_) return -1;
    const u64 now = now_ns();
    return term_guess_due_ns_ <= now ? 0 : static_cast<int>((term_guess_due_ns_ - now) / 1'000'000 + 1);
}

// The terminal tab in front of the pane under a point.
bool App::term_hit(int px, int py, Pane** pane) {
    u64 line = 0;
    u32 col = 0;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->term || !TermTabs::hit(*p->doc->term, px, py, font_->cell_w(), font_->cell_h(), &line, &col)) continue;
        *pane = p.get();
        return true;
    }
    return false;
}

bool App::term_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    if (!term_hit(px, py, &pane)) return false;
    focus_pane(pane);
    terms().tabs.mouse_down(*pane->doc->term, b, px, py, SDL_GetModState());
    dirty_ = true;
    return true;
}

bool App::term_mouse_motion(const SDL_MouseMotionEvent& m) {
    const std::vector<TermView*> on_show = term_views();
    bool changed = false;
    if (on_show.empty() || !terms().tabs.mouse_motion(on_show, static_cast<int>(m.x * density_), static_cast<int>(m.y * density_), m.state & SDL_BUTTON_LMASK, SDL_GetModState(), &changed))
        return false;
    if (changed) dirty_ = true;
    return true;
}

void App::term_mouse_up() {
    const std::vector<TermView*> on_show = term_views();
    if (!on_show.empty()) terms().tabs.mouse_up(on_show, static_cast<int>(mouse_x_ * density_), static_cast<int>(mouse_y_ * density_), SDL_GetModState());
}

bool App::term_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    const int px = static_cast<int>(mouse_x_ * density_), py = static_cast<int>(mouse_y_ * density_);
    if (!term_hit(px, py, &pane)) return false;
    if (terms().tabs.wheel(*pane->doc->term, w.y, px, py, SDL_GetModState())) dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- for the tests

// The screen of the terminal in front, its non-empty rows joined by "|", and the cursor.
std::string App::term_dump() { return pane_->doc->term ? terms().tabs.dump(*pane_->doc->term) : "no terminal"; }

std::string App::term_dim_dump() { return pane_->doc->term ? TermTabs::dim_dump(*pane_->doc->term) : "no terminal"; }

i64 App::term_pid(u64 doc) {
    const Doc* d = find_doc(doc);
    return d && d->term ? TermTabs::pid(*d->term) : 0;
}

std::string App::term_tty(u64 doc) {
    const Doc* d = find_doc(doc);
    return d && d->term ? TermTabs::tty(*d->term) : std::string();
}

// A command's program ended from here (the Run button's Stop): its tab
// stays, with what it wrote, and says it was stopped when it has ended.
void App::term_stop(u64 doc, bool hard) {
    Doc* d = find_doc(doc);
    if (!d && dock_ && dock_->away)  // (the terminals' split hidden)
        for (const std::shared_ptr<Doc>& h : dock_->away->docs)
            if (h->id == doc) d = h.get();
    if (d && d->term) terms().tabs.stop(*d->term, hard);
}

// Waits (10 s at most) until the program of the terminal in front has ended.
void App::term_end() {
    // (The terminal in front, else the hidden split's.)
    std::shared_ptr<TermView> v = pane_->doc->term;
    if (!v && dock_ && dock_->away && dock_->away->doc) v = dock_->away->doc->term;
    settle_until([&] { return !v || TermTabs::ended(*v); }, 10'000);
    term_sync();
}

// Cmd+click on the first place this text shows in a terminal on show (in
// front in its split), its first letter, as a real click would be: on the
// screen, else in the history, scrolled to the top of the view. A new size
// held while it settles (termtabs.cpp's layout) is waited for first: the
// lines are where they are once it has, as a person sees them.
bool App::term_click_text(const std::string& text) {
    settle_until([&] { return !terms().tabs.held_until(); }, 2'000);
    for (TermView* const v : term_views()) {
        float x = 0, y = 0;
        if (!terms().tabs.text_at(*v, text, &x, &y)) continue;
        SDL_Event e{};
        e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.clicks = 1;
        e.button.x = x / density_;
        e.button.y = y / density_;
        const SDL_Keymod was = SDL_GetModState();
        SDL_SetModState(kPrimaryMod);
        handle(e);
        e.type = SDL_EVENT_MOUSE_BUTTON_UP;
        handle(e);
        SDL_SetModState(was);
        return true;
    }
    return false;
}

// Waits (10 s at most) until the screen of the terminal in front shows this text.
bool App::term_wait(const std::string& text) {
    if (!pane_->doc->term) return false;
    const std::shared_ptr<TermView> v = pane_->doc->term;
    return settle_until([&] { return TermTabs::shows(*v, text); }, 10'000);
}

bool App::term_wait_last(const std::string& text) {
    if (!pane_->doc->term) return false;
    const std::shared_ptr<TermView> v = pane_->doc->term;
    return settle_until([&] { return TermTabs::last_row_is(*v, text); }, 10'000);
}

// ---------------------------------------------------------------- its lines as text

bool App::term_lines(const Doc& d, TermLines* out) { return d.term && TermTabs::lines(*d.term, out); }

// A run that failed: its output, where the first problem has scrolled off
// the top, scrolled back to show the row its first problem is said on (the
// earliest of those said; found by its file and line, else its words).
void App::build_show_first_problem(u64 doc) {
    Doc* d = find_doc(doc);
    if (!d || !d->term) return;
    TermLines tl;
    TermTabs::lines(*d->term, &tl);
    u64 best = ~0ull;
    const std::vector<BuildProblem>& found = builds().build_problems();
    for (size_t i = 0; i < found.size() && i < 64; ++i) {
        const BuildProblem& p = found[i];
        std::vector<std::string> said;
        if (!p.path.empty()) said.push_back(p.path.substr(p.path.find_last_of('/') + 1) + ":" + std::to_string(p.line) + (p.col ? ":" + std::to_string(p.col) : std::string()));
        std::string m = p.message.substr(0, std::min<size_t>(p.message.find('\n'), 60));
        while (!m.empty() && (m.back() == ' ' || m.back() == '\t')) m.pop_back();
        if (m.size() >= 8) said.push_back(m);
        for (const std::string& s : said)
            if (const size_t at = tl.text.find(s); at != std::string::npos) {
                const u64 row = static_cast<u64>(std::upper_bound(tl.rows.begin(), tl.rows.end(), at) - tl.rows.begin()) - 1;
                best = std::min(best, row);
                break;
            }
    }
    if (best == ~0ull) return;
    TermTabs::view_line(*d->term, tl.first + best, true);
    dirty_ = true;
}

void App::term_view_line(const Doc& d, u64 line) {
    if (!d.term) return;
    TermTabs::view_line(*d.term, line);
    dirty_ = true;
}

// The terminal in front (else one on show) as a tab of text: what it
// keeps as it is now, for reading, Vim's keys and all. (Taken once: it does
// not follow the terminal.)
void App::term_lines_tab() {
    Doc* from = pane_->doc && pane_->doc->term ? pane_->doc : nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (!from && p->doc && p->doc->term) from = p->doc;
    if (!from) return notify("No terminal to take the lines of");
    TermLines lines;
    term_lines(*from, &lines);
    const std::string title = from->title + " (lines)";
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = true;
    d->ed.open_bytes({}, lines.text);
    d->ed.mark_saved();
    d->ed.move_to(d->ed.buf.line_start(d->ed.buf.line_count() - 1), false);  // (at the last line, as the terminal is at its bottom)
    tab_show(pane_->tab + 1);
    panel_focus(false);
    scroll_to_cursor();
    dirty_ = true;
}

// "Read the terminal's report as problems": what the terminal in front (or
// the one given) printed, read as a build's output is (a sanitizer's
// report, its stacks; a compiler's errors), into the Problems tab under its
// name, in place of what it gave before.
void App::term_report_problems(u64 doc) {
    Doc* from = doc ? find_doc(doc) : pane_->doc && pane_->doc->term ? pane_->doc : nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (!from && p->doc && p->doc->term) from = p->doc;
    if (!from || !from->term) return notify("No terminal to read a report from");
    TermLines lines;
    term_lines(*from, &lines);
    std::string dir = TermTabs::cwd_now(*from->term);
    if (dir.empty()) dir = TermTabs::folder(*from->term);
    BuildScan scan(dir);
    scan.feed(lines.text);
    scan.finish();
    std::vector<BuildProblem> found = std::move(scan.found());
    if (found.empty()) return notify("Nothing in " + from->title + "'s lines reads as a problem", 1);
    const size_t n = found.size();
    builds().build_given("Terminal: " + from->title, "terminal", std::move(found));
    notify(std::to_string(n) + (n == 1 ? " problem" : " problems") + " from " + from->title + ", in the Problems tab");
}

// For the tests' driver: a terminal tab's screen, as JSON members (its
// size, its rows as text), after a comma.
std::string App::term_state_json(const Doc& d) { return d.term ? TermTabs::state_json(*d.term) : std::string(); }

// ---------------------------------------------------------------- its shell's commands

void App::term_prompt(int by) {
    if (!pane_->doc->term) return notify("The prompts are a terminal's: none is in front");
    std::string why;
    if (!TermTabs::prompt_step(*pane_->doc->term, by, &why) && !why.empty()) notify(why);
    dirty_ = true;
}

void App::term_select_output() {
    if (!pane_->doc->term) return notify("A command's output is a terminal's: none is in front");
    std::string why;
    if (!TermTabs::select_output(*pane_->doc->term, &why)) notify(why);
    dirty_ = true;
}

std::string App::term_marks_dump() { return pane_->doc->term ? TermTabs::marks_dump(*pane_->doc->term) : "no terminal"; }

// Cmd+click on a link a program put on its text: a file's (file://, on the
// machine the terminal is on) opened in a split with text; a web page's or
// mail's, by the system's opener; another kind, the same once allowed.
void App::term_open_uri(const std::string& uri, const std::string& dir) {
    if (uri.starts_with("file://")) {
        const size_t slash = uri.find('/', 7);
        std::string path;
        const std::string raw = slash == std::string::npos ? std::string() : uri.substr(slash);
        for (size_t i = 0; i < raw.size(); ++i) {  // (%-escapes)
            if (raw[i] == '%' && i + 2 < raw.size() && std::isxdigit(static_cast<unsigned char>(raw[i + 1])) && std::isxdigit(static_cast<unsigned char>(raw[i + 2]))) {
                path += static_cast<char>(std::stoi(raw.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else {
                path += raw[i];
            }
        }
        if (path.empty()) return;
        std::string host, there;
        if (split_remote(dir, &host, &there)) path = dir.substr(0, dir.size() - there.size()) + path;
        go_to_place(path, 0, 0);
        return;
    }
    // A local address on another machine (a server run in a terminal there):
    // reached here first, then opened at the forward's port.
    if (std::string host, there; split_remote(dir, &host, &there) && (uri.starts_with("http://") || uri.starts_with("https://")))
        if (const std::vector<PrintedPort> ports = blit::ports_printed(uri); ports.size() == 1 && uri.find(ports[0].url) == 0 && !ports[0].url.empty())
            return forwards().forward_browse(host, ports[0].port, uri);
    // Any other scheme is asked about first, the whole address shown: a link
    // in untrusted output (another machine's, a file cat'ed) can hide one
    // that starts an app (smb:, vscode:, x-apple.systempreferences:) behind
    // harmless text.
    std::string scheme = uri.substr(0, uri.find(':'));
    for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (scheme == "http" || scheme == "https" || scheme == "mailto") return open_url(uri);
    std::string shown = uri.substr(0, 300);
    for (char& c : shown)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
    find_choose_item("The link is not a web page's: open " + shown + (uri.size() > 300 ? "\xE2\x80\xA6" : "") + "?", {"Open it", "Cancel"}, [this, uri](int i) {
        if (i == 0) open_url(uri);
    });
}

// ---------------------------------------------------------------- copy mode, pasting, broadcasting, sending lines

// The terminal in front, else the one last used, brought to the front with the keyboard (from the command menu in a file).
Doc* App::term_front_or_last() {
    if (pane_->doc->term) return pane_->doc;
    if (dock_ && dock_->away)
        for (const std::shared_ptr<Doc>& h : dock_->away->docs)
            if (h->id == term_last_) dock_show(pane_);
    Pane* p = nullptr;
    size_t at = 0;
    Doc* d = term_last_ ? find_doc(term_last_, &p, &at) : nullptr;
    if (!d || !d->term) return nullptr;
    Pane* const was = pane_;
    pane_ = p;
    tab_show(at);
    pane_ = was;
    focus_pane(p);
    panel_focus(false);
    return d;
}

void App::term_copy_mode() {
    Doc* d = term_front_or_last();
    if (!d) return notify("Copy mode is a terminal's: none is open");
    terms().tabs.vi_enter(*d->term);
    dirty_ = true;
}

// A terminal tab by its id, in the hidden split too.
Doc* App::term_doc(u64 id) {
    Doc* d = find_doc(id);
    if (!d && dock_ && dock_->away)
        for (const std::shared_ptr<Doc>& h : dock_->away->docs)
            if (h->id == id) d = h.get();
    return d && d->term ? d : nullptr;
}

// Several lines pasted into a shell that would run each as it comes: asked
// first, as a list to choose from (the paste waits; nothing else does).
void App::term_paste_ask(u64 doc, const std::string& text) {
    std::string_view body = text;
    while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) body.remove_suffix(1);
    const size_t lines = static_cast<size_t>(std::ranges::count(body, '\n')) + 1;
    std::vector<std::string> items = {"Paste the " + std::to_string(lines) + " lines", "Paste them as one line", "Cancel"};
    find_choose_item("Paste " + std::to_string(lines) + " lines into the terminal? Each runs as it comes", std::move(items), [this, doc, text](int i) {
        Doc* d = term_doc(doc);
        if (!d || (i != 0 && i != 1)) return;
        std::string t = text;
        if (i == 1) {  // (one line: the line breaks as spaces, none at the end)
            while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
            std::string one;
            for (size_t k = 0; k < t.size(); ++k) {
                if (t[k] == '\r' && k + 1 < t.size() && t[k + 1] == '\n') continue;
                one += t[k] == '\n' || t[k] == '\r' ? ' ' : t[k];
            }
            t = std::move(one);
        }
        terms().tabs.paste_text(*d->term, t);
        dirty_ = true;
    });
}

// Each terminal tab, the hidden split's too.
static void each_term(const std::vector<std::unique_ptr<Pane>>& panes, const Pane* hidden, const std::function<void(Doc&)>& fn) {
    for (const std::unique_ptr<Pane>& p : panes)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d->term) fn(*d);
    if (hidden)
        for (const std::shared_ptr<Doc>& d : hidden->docs)
            if (d->term) fn(*d);
}

void App::term_broadcast(int how) {
    const Pane* hidden = dock_ ? dock_->away.get() : nullptr;
    auto shell = [](const TermView& v) { return !TermTabs::ended(v) && !TermTabs::keep(v) && !TermTabs::follow(v) && !TermTabs::stream(v); };
    if (how == 0) {
        Doc* d = term_front_or_last();
        if (!d) return notify("Broadcasting is a terminal's: none is open");
        TermView& v = *d->term;
        TermTabs::set_broadcast(v, !TermTabs::broadcasting(v));
    } else {
        each_term(panes_, hidden, [&](Doc& d) { TermTabs::set_broadcast(*d.term, how > 0 && shell(*d.term)); });
    }
    size_t n = 0;
    each_term(panes_, hidden, [&](Doc& d) { n += TermTabs::broadcasting(*d.term) ? 1 : 0; });
    notify(n == 0 ? std::string("No terminal broadcasts what is typed")
           : n == 1 ? std::string("Typing broadcast: 1 terminal (turn it on in another to type into both)")
                    : "Typing broadcast to " + std::to_string(n) + " terminals");
    dirty_ = true;
}

void App::term_broadcast_to(const TermView& from, std::string_view bytes) {
    each_term(panes_, dock_ ? dock_->away.get() : nullptr, [&](Doc& d) {
        if (d.term.get() != &from && TermTabs::broadcasting(*d.term) && !TermTabs::ended(*d.term)) terms().tabs.send(*d.term, bytes);
    });
    dirty_ = true;
}

// The lines selected (in Vim, Visual mode's), else the cursor's line (and
// the cursor to the next), to the terminal that last had the keyboard,
// as a paste, and run; a terminal opened in the split along the bottom if
// there is none. The keyboard stays in the file.
void App::term_send_lines() {
    if (pane_->doc->term) return notify("Sending lines is a file's: a terminal is in front");
    Editor& ed = pane_->doc->ed;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    const bool chosen = cfg_.modal ? vim_selection(&lo, &hi) : ed.has_selection();
    if (!chosen) {
        const u64 line = ed.buf.line_of(ed.cursor());
        lo = ed.buf.line_start(line), hi = ed.line_end(line);
        if (line + 1 < ed.buf.line_count()) {
            ed.move_to(ed.buf.line_start(line + 1), false);
            scroll_to_cursor();
        }
    }
    std::string text = ed.buf.text(lo, hi - lo);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    if (text.empty()) return notify("Nothing to send: the line is blank");
    if (chosen && cfg_.modal) vim_->keys(ed, "<Esc>");  // (Visual mode ends)
    Doc* d = term_doc(term_last_);
    if (d && (TermTabs::ended(*d->term) || TermTabs::keep(*d->term) || TermTabs::follow(*d->term))) d = nullptr;
    if (!d) {  // (none: one in the terminals' split, the keyboard back in the file)
        Pane* const from = pane_;
        TermDock::enter(*this, false);
        d = pane_ != from && pane_->doc && pane_->doc->term ? pane_->doc : nullptr;
        bool still = false;
        for (const std::unique_ptr<Pane>& q : panes_) still |= q.get() == from;
        if (still) focus_pane(from);
        if (!d) return;
    } else if (dock_ && dock_->away) {  // (in the hidden split: it comes back)
        for (const std::shared_ptr<Doc>& h : dock_->away->docs)
            if (h.get() == d) dock_show(pane_);
    }
    term_last_ = d->id;
    terms().tabs.paste_text(*d->term, text, true);
    dirty_ = true;
}

std::vector<Doc*> App::term_all() {
    std::vector<Doc*> out;
    each_term(panes_, dock_ ? dock_->away.get() : nullptr, [&](Doc& d) { out.push_back(&d); });
    return out;
}

// A session's terminals: a shell in each folder (one gone: the project's),
// in the split along the bottom, the keyboard left where it is.
void App::term_restore(const std::vector<std::string>& dirs) {
    Pane* const from = pane_;
    const std::string* root = panel_root();
    for (const std::string& dir : dirs) {
        const std::string at = is_remote(dir) || fs_kind(dir) == 2 ? dir : root ? *root : default_workdir();
        TermDock::enter(*this, true, at);
    }
    if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == from; })) focus_pane(from);
    dirty_ = true;
}

// ---------------------------------------------------------------- following a file

// A file followed as it grows: a terminal tab beside the one in front, kept
// for reading, fed by tail -F (on the machine the file is on, through the
// agent there); its lines' problems in the Problems tab, under its name.
void App::term_follow(const std::string& given) {
    std::string path = given.empty() && !pane_->doc->term ? pane_->doc->ed.path : given;
    if (path.empty()) return notify("No file to follow: a file's tab in front, or one named");
    if (!is_remote(path)) path = full_path(path);
    std::string host, there;
    const bool remote = split_remote(path, &host, &there);
    TermTabs::Start s;
    s.follow = remote ? there : path;
    s.dir = parent_of(path);
    s.title = "Follow: " + path.substr(path.rfind('/') + 1);
    place_panes(px_w_, px_h_);
    {
        const int cw = text_cw(), ch = text_ch();
        const int top = std::min(pane_->y0 + tabs_px(), pane_->y1);
        TermTabs::grid(pane_->x1 - pane_->x0, pane_->y1 - top, cw, ch, &s.cols, &s.rows);
    }
    std::string err;
    std::shared_ptr<TermView> v = terms().tabs.open(s, &err);
    if (!v) return notify("Cannot follow " + path + ": " + err, 1);
    const size_t at = std::min(pane_->tab + 1, pane_->docs.size());
    Doc* d = add_doc(at);
    d->title = remote ? s.title + " (" + host + ")" : s.title;
    d->read_only = true;
    TermTabs::set_doc(*v, d->id);
    d->term = std::move(v);
    tab_show(at);
    panel_focus(false);
    dirty_ = true;
}

// A terminal tab for the program's input and output: in the terminals'
// split, as the build's output is; the keyboard stays where it was.
u64 App::term_docked(const std::string& dir, const std::string& command, const std::string& title) {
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

}  // namespace blit

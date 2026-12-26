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
#include "appcrash.hpp"
#include "hops.hpp"
#include "paths.hpp"
#include "perfhud.hpp"
#include "appcommands.hpp"
#include "appterm.hpp"
#include "apptermdock.hpp"
#include "appdebug.hpp"
#include "appflashdump.hpp"
#include "appserial.hpp"
#include "apppython.hpp"
#include "apptcl.hpp"
#include "appforward.hpp"
#include "appkept.hpp"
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
#include "strutil.hpp"
#include "termblocks.hpp"
#include "termkeep.hpp"
#include "termtabs.hpp"
#include "tokens.hpp"
#include "vim.hpp"

namespace blit {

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

// How long a kept terminal may be idle, in seconds (0: for ever).
u64 keep_idle_s(const Config& c) { return c.term_keep_idle > 0 ? std::max<u64>(static_cast<u64>(c.term_keep_idle * 3600), 1) : 0; }

}  // namespace

u64 App::term_open(const std::string& dir_given, const std::string& command, const std::string& title, std::string_view hint, bool console,
                   std::shared_ptr<const BuildMatchers> matchers, const CrashOptions* crash, bool outlives) {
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
    s.outlives = outlives && !console && cfg_.term_keep && terms_keep();  // (the Python console's program is this blit's to talk to)
    s.root = session_folder();
    s.idle_s = keep_idle_s(cfg_);
    s.env = command.empty() && !console ? terms().env(s.dir) : project_env(s.dir, 0).vars;  // (as it has come: asked now if it has not been, for the next)
    if (!command.empty() && !is_remote(s.dir)) s.path_after = known_tool_dirs();  // (a task's, a run's: the programs blit finds by itself found by it too)
    if (!command.empty() && !console && !is_remote(s.dir)) {  // (wokwi-cli's, gh's token from the keychain: tokens.hpp)
        std::string unread;
        s.secret_env = token_env(command, &unread);
        if (!unread.empty()) notify(unread, 1);
    }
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
    std::shared_ptr<TermView> v = terms().tabs().open(s, &err);
    if (!v) {
        tell(SDL_MESSAGEBOX_ERROR, ("Cannot start a terminal: " + err).c_str());
        return 0;
    }
    std::string host, there;
    const bool remote = split_remote(s.dir, &host, &there);
    const size_t at = std::min(pane_->tab + 1, pane_->docs.size());  // (after the tab in front; first in a split with none yet)
    Doc* d = add_doc(at);
    d->title = !title.empty() ? (remote ? title + " (" + hop_label(host) + ")" : title) : remote ? "Terminal: " + hop_label(host) : "Terminal";  // (a build's there names its machine)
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
u64 App::term_open_serial(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash, bool lent) {
    const std::string* root = panel_root();
    std::shared_ptr<TermView> v = terms().tabs().open_serial(root ? *root : default_workdir(), id, cfg, ret, crash, lent);
    const std::string title = TermTabs::serial(*v)->title();
    return term_put_monitor(std::move(v), title, true);
}

// A board's stream's tab (linktab.hpp): an RTT channel, its semihosting
// output, in the terminals' split; its crash dumps decoded as a serial
// tab's are. The keyboard stays where it is unless `focus`.
u64 App::term_open_link(LinkSpec spec, const CrashOptions& crash, bool focus) {
    const std::string* root = panel_root();
    SerialReturn ret = SerialReturn::kLF;  // (RTT shells, as SEGGER's and probe-rs's prompts, take LF)
    serial_return_parse(cfg_.rtt_line_end, &ret);
    std::shared_ptr<TermView> v = terms().tabs().open_link(root ? *root : default_workdir(), std::move(spec), ret, crash);
    const std::string title = TermTabs::link(*v)->title();
    return term_put_monitor(std::move(v), title, focus);
}

void App::tab_go(u64 id) {
    if (!find_doc(id) && find_doc_any(id)) dock_show(pane_);
    Pane* in = nullptr;
    size_t at = 0;
    if (!find_doc(id, &in, &at)) return;
    focus_pane(in);
    tab_show(at);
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
            TermTabs::News n = terms().tabs().sync(v);
            if (n.output && k < panes_.size() && p->doc == &d) {  // (on show: term_layout's)
                shown = true;
                if (AppWindow* w = p->win ? window_of(p->win) : nullptr) w->dirty = true;
            }
            if (!n.notes.empty() || !n.printed.empty() || !n.notices.empty() || !n.matches.empty() || !n.found.empty() || n.found_new || !n.results.empty() || n.outcome ||
                n.progress || n.steps || (n.ended && !d.term_closed) || (!n.title.empty() && n.title != d.title && d.title_own.empty()))
                shown = true;
            // A program's notifications: the system's, while blit is behind
            // another window (terminal.notify), else the bottom line.
            for (auto& [title, body] : n.notes) {
                const std::string head = title.empty() ? d.title : title;
                if (!front_ && cfg_.term_notify && notify_missing().empty()) system_say(head, body, d.id);  // (a click on it: this terminal)
                else notify(body.empty() ? head : head + ": " + body);
            }
            // A terminal nobody looks at (behind another tab, in the hidden
            // split, or blit behind another window): a command that ran long
            // and has ended, else a bell, said the same way. (A build's own
            // tab says how it went itself: build_ended.)
            if (const bool behind = !front_ || k == panes_.size() || p->doc != &d || put_away(*p); behind && (n.done || n.bell)) {
                std::string what;
                int level = 0;
                if (n.done && cfg_.term_notify_after > 0 && static_cast<double>(n.done->took_ns) >= cfg_.term_notify_after * 1e9) {
                    std::string line = n.done->line.empty() ? std::string("A command") : text_cut(n.done->line.substr(0, n.done->line.find('\n')), 60);
                    const bool bad = n.done->exit > 0;
                    what = line + (bad ? " failed (exit " + std::to_string(n.done->exit) + ")" : std::string(" ended")) + " after " + term_took_text(n.done->took_ns);
                    level = bad ? 1 : 0;
                } else if (n.bell && cfg_.term_bell && TermTabs::bell_new(v)) {
                    what = "the bell rang";
                }
                if (!what.empty()) {
                    shown = true;
                    if (!front_ && cfg_.term_notify && notify_missing().empty()) system_say(d.title, what, d.id);
                    else notify_act(d.title + ": " + what, level, "Show it", [this, id = d.id] { tab_go(id); });
                }
            }
            if (!n.printed.empty()) forwards().ports_printed(TermTabs::host(v), std::move(n.printed));  // (there: addresses its programs printed, offered)
            if (n.sanitizer)  // (a sanitizer's report in a shell's output: its stacks offered as problems)
                notify_act("A sanitizer's report in " + d.title, 0, "Read it as problems", [this, id = d.id] { terms().report_problems(id); });
            for (std::string& c : n.cores) crash_decode().core_came(std::move(c));  // (a core dump in it: kept, and offered to the debugger)
            for (const FlashDumpSaid& s : n.flash_dumps) flash_dump().said(s);  // (one it keeps in its flash: offered to be read)
            if (n.follow) {  // (a follow-file tab's: the problems in its lines under its name in the Problems tab; its end said, its tab kept)
                if (n.found_new) builds().build_crashes(d.id, d.title, std::move(n.found));
                if (n.ended && !d.term_closed) {
                    d.term_closed = true;
                    terms().tabs().say_ended(v, n.status, {});
                }
                continue;
            }
            if (n.monitor) {  // (a serial monitor's, a board's stream's: named for its port and speed, what its reader has to say, and the crashes it found)
                for (auto& [text, level] : n.notices) notify(text, level);
                for (const std::string& line : n.matches) {  // (watched for: said as a terminal's own notifications are)
                    if (!front_ && cfg_.term_notify && notify_missing().empty()) system_say(d.title, line, d.id);
                    else notify_act(d.title + ": " + line, 1, "Show it", [this, id = d.id] { tab_go(id); });
                }
                if (std::string& own = d.title_own.empty() ? d.title : d.title_own; own != n.title) {
                    own = std::move(n.title);
                    builds().build_crashes(d.id, d.title, {});
                }
                if (n.found_new) builds().build_crashes(d.id, d.title, std::move(n.found));
                serial_mon().plot_news(d);
                continue;
            }
            if (TermTabs::joined(v)) {  // (one left running, joined: a task's run no longer, its problems are its tab's own)
                if (n.found_new || !n.found.empty()) builds().build_crashes(d.id, d.title, std::move(n.found));
                n.results.clear(), n.outcome.reset(), n.progress.reset(), n.steps.reset();
            }
            if (!n.found.empty()) build_found(d.id, std::move(n.found));
            if (!n.results.empty() || n.outcome) build_outcome(d.id, std::move(n.results), n.outcome ? &*n.outcome : nullptr);
            if (n.progress) builds().build_progress(d.id, *n.progress);
            if (n.steps) builds().build_steps(d.id, *n.steps);
            if (!n.title.empty()) (d.title_own.empty() ? d.title : d.title_own) = n.title;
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
                terms().tabs().say_ended(v, status, n.missing);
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
            terms().tabs().say_ended(v, n.status, n.missing);  // (why, if it never started, is on the screen already)
        }
    }
    if (shown) dirty_ = true;
}

// ---------------------------------------------------------------- the terminals' split

App::TermDock& App::term_dock() {
    if (!dock_) dock_ = std::make_shared<TermDock>();
    return *dock_;
}

bool App::dock_hidden() const { return dock_ && dock_->away; }
bool App::dock_hidden_is(u64 id) const { return dock_hidden() && dock_->away->id == id; }

void App::each_tab_any(const std::function<void(Doc&)>& each) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) each(*d);
    if (dock_ && dock_->away)
        for (const std::shared_ptr<Doc>& d : dock_->away->docs) each(*d);
}

Doc* App::find_doc_any(u64 id) {
    Doc* d = find_doc(id);
    if (!d && dock_ && dock_->away)
        for (const std::shared_ptr<Doc>& h : dock_->away->docs)
            if (h->id == id) d = h.get();
    return d;
}

Pane* App::dock_pane() const {
    if (!dock_ || !dock_->id || panes_.size() < 2) return nullptr;  // (the only split left is not along the bottom of anything)
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == dock_->id) return last_split(p.get()) ? nullptr : p.get();
    return nullptr;
}

// The split a file or a view opened now goes into: the one in front, but
// for the terminals' split, whose rows are few: the split the keyboard came
// from, else the one it is below, else another.
Pane* App::open_target() {
    if (pane_ && pane_ == drawer_pane())  // (from the drawer: the split it is over)
        if (Pane* const host = host_of(pane_)) return host;
    if (Pane* const r = ref_pane(); r && pane_ == r && !ref_filling_) {  // (the reference slot keeps what is pinned: the split the keyboard came from, the one last focused)
        Pane* back = nullptr;
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p.get() != r && p.get() != dock_pane() && !p->floating && p->doc && (!back || p->focused_ns > back->focused_ns)) back = p.get();
        return back ? back : pane_;
    }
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
    if (below->floating)
        if (Pane* const host = host_of(below)) below = host;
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
    if (p->floating) return drawer_close();  // (it is in the drawer)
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
    if (k.away) k.away->unwrap();  // (hidden, it is told of no file that closes: made again when it shows)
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
    if (!from_dock) k.back = from->floating ? from->host : from->id;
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
    for (const auto& [doc, tab] : terms().serials())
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
        const std::string home = home_dir();
        dir = !home.empty() ? home : "/";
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
    import importlib.util, os, sys
    base = os.getcwd() + os.sep
    seen = {}
    busy = [False]
    basic = sys.version_info < (3, 13) or bool(os.environ.get("PYTHON_BASIC_REPL"))

    # (Python's kept bytecode is known by its source's size and second: one
    # written again within a second, as long as before, would be the old one.)
    def again(m, f):
        try:
            os.remove(importlib.util.cache_from_source(f))
        except (OSError, NotImplementedError):
            pass
        importlib.reload(m)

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
                    again(m, f)
                except Exception as e:
                    sys.stderr.write("autoreload of %s: %s: %s\n" % (name, type(e).__name__, e))

    # (A module's time as it is run, so that an edit made right after its
    # import is one at the next statement.)
    def ran(code):
        f = getattr(code, "co_filename", "")
        if getattr(code, "co_name", "") != "<module>" or not f.endswith(".py"):
            return
        try:
            f = os.path.abspath(f)
            seen[f] = os.stat(f).st_mtime_ns
        except OSError:
            pass

    def hook(event, args):
        if event == "exec" and args:
            return ran(args[0])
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
                if (dock_show(editing)) return py_console(keyboard);
                break;  // (no room for that split: one in the split in front)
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
            terms().tabs().python_code(*v, std::exchange(py_code_, {}));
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
    terms().tabs().python_code(*v, code);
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
            const bool joined = word("elif") || word("else") || word("except") || word("finally");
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
                if (lines.back().ends_with('\r')) lines.back().remove_suffix(1);
                at = nl + 1;
            }
            if (size_t a = 0, b = 0; python_statement(lines, static_cast<size_t>(line), &a, &b)) line = a, end = b;
        }
        lo = ed.buf.line_start(line), hi = ed.line_end(end);
        u64 next = end + 1;
        while (next < ed.buf.line_count() && blank(next)) ++next;  // (to the next statement, past blank lines)
        if (next < ed.buf.line_count()) {
            ed.move_to(ed.buf.line_start(next), false);
            scroll_to_cursor();
        }
    }
    py_send(ed.buf.text(lo, hi - lo));
}

// ---------------------------------------------------------------- what runs in one

// Closing a terminal whose program still runs ends it: asked first.
bool App::term_may_close(size_t i) {
    if (i >= pane_->docs.size() || !pane_->docs[i]->term) return true;
    std::string what;
    if (!TermTabs::busy_with(*pane_->docs[i]->term, &what)) return true;
    tab_show(i);  // what the question is about
    return confirm((what.empty() ? std::string("A program") : "'" + what + "'") + " is still running in this terminal. Close it?", "Close");
}

// ---------------------------------------------------------------- drawing, keys, the mouse

// The terminal tab in front of each split drawn over its text area.
void App::term_layout(FrameDesc& fd, bool drawer) {
    const perf::Scope term_time(perf::kTerminals);  // (the performance HUD: appperfhud.cpp)
    std::vector<TermTabs::Placed> on_show;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->term && pane->floating == drawer)  // (the drawer's after everything under it: appdrawer.cpp)
            on_show.push_back({pane->doc->term.get(), pane->x0, pane->text_y, pane->x1 - pane->x0, pane->y1 - pane->text_y, pane.get() == pane_ && !find_open_ && !panel_has_keyboard() && front_, pane->font});
    if (pane_->doc && pane_->doc->term && !TermTabs::keep(*pane_->doc->term) && !TermTabs::follow(*pane_->doc->term)) term_last_ = pane_->doc->id;  // (where sent lines go)
    if (front_)
        for (const TermTabs::Placed& s : on_show) TermTabs::seen(*s.view);
    if (!on_show.empty()) terms().tabs().layout(on_show, fd);
    // (A screen held mid-change, synchronized output: drawn by then all the same.)
    if (const u64 held = on_show.empty() ? 0 : terms().tabs().held_until()) terms().guess_due(held);
    // (Guesses with no echo: a frame when they go, however slow the echoes have been.)
    if (const u64 gone = on_show.empty() ? 0 : terms().tabs().guesses_until()) terms().guess_due(gone);
}

// The terminals in front of their splits.
std::vector<TermView*> App::term_views() const {
    std::vector<TermView*> out;
    const Pane* const drawer = drawer_pane();  // (over the others: the mouse is its alone)
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->term && (!drawer || pane.get() == drawer)) out.push_back(pane->doc->term.get());
    return out;
}

// A file or folder dropped on a terminal is its path, typed at the prompt as
// a word of the shell's (a string of Python's in the Python console), with a
// space after it for the next one. Not to a board's port or stream, a file
// followed or a program that has ended, nor a name with a line break in it:
// those open the file, as a drop anywhere else does.
bool App::term_dropped(const std::string& file, float x, float y) {
    const int px = static_cast<int>(x * density_), py = static_cast<int>(y * density_);
    Pane* const p = pane_at(px, py);
    if (!p || !p->doc || !p->doc->term || py < p->text_y) return false;
    TermView& v = *p->doc->term;
    if (TermTabs::ended(v) || TermTabs::follow(v) || TermTabs::stream(v)) return false;
    if (std::ranges::any_of(file, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; })) return false;
    std::string word;
    if (TermTabs::python(v)) {
        word = "\"";
        for (const char c : file) word += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
        word += "\"";
    } else {
        word = sh_word(file);
    }
    focus_pane(p);
    terms().tabs().paste_text(v, word + " ");
    dirty_ = true;
    return true;
}

// The terminal tab in front of the pane under a point.
bool App::term_hit(int px, int py, Pane** pane) {
    u64 line = 0;
    u32 col = 0;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->term || pane_at(px, py) != p.get() || !TermTabs::hit(*p->doc->term, px, py, font_->cell_w(), font_->cell_h(), &line, &col)) continue;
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
    terms().tabs().mouse_down(*pane->doc->term, b, px, py, SDL_GetModState());
    dirty_ = true;
    return true;
}

bool App::term_mouse_motion(const SDL_MouseMotionEvent& m) {
    const std::vector<TermView*> on_show = term_views();
    bool changed = false;
    if (on_show.empty() || !terms().tabs().mouse_motion(on_show, static_cast<int>(m.x * density_), static_cast<int>(m.y * density_), m.state & SDL_BUTTON_LMASK, SDL_GetModState(), &changed))
        return false;
    if (changed) dirty_ = true;
    return true;
}

void App::term_mouse_up() {
    const std::vector<TermView*> on_show = term_views();
    if (!on_show.empty()) terms().tabs().mouse_up(on_show, static_cast<int>(mouse_x_ * density_), static_cast<int>(mouse_y_ * density_), SDL_GetModState());
}

bool App::term_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    const int px = static_cast<int>(mouse_x_ * density_), py = static_cast<int>(mouse_y_ * density_);
    if (!term_hit(px, py, &pane)) return false;
    if (terms().tabs().wheel(*pane->doc->term, w.y, px, py, SDL_GetModState())) dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- for the tests

// Waits (10 s at most) until the program of the terminal in front has ended.
void App::term_end() {
    // (The terminal in front, else the hidden split's.)
    std::shared_ptr<TermView> v = pane_->doc->term;
    if (!v && dock_ && dock_->away && dock_->away->doc) v = dock_->away->doc->term;
    settle_until([&] { return !v || TermTabs::ended(*v); }, 10'000);
    term_sync();
}

// ---------------------------------------------------------------- its lines as text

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

// ---------------------------------------------------------------- its shell's commands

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
    terms().tabs().vi_enter(*d->term);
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
    term_send_text(text);
}

// Text to the terminal that last had the keyboard, as a paste, and run (a
// terminal opened in the split along the bottom if there is none); the
// keyboard stays where it is. ("Send the lines to the terminal" and "Pipe
// the selection to…".)
void App::term_send_text(const std::string& text) {
    Doc* d = terms().doc(term_last_);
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
    terms().tabs().paste_text(*d->term, text, true);
    dirty_ = true;
}

// ---------------------------------------------------------------- terminals that outlive blit

bool App::terms_keep() const { return !opt_.clean && !opt_.notes && (win_ || std::getenv("BLIT_TERM_KEEP")); }

u64 App::term_join(const KeptInfo& k, bool focus) {
    TermTabs::Start s;
    s.matchers = script_matchers({});
    const CrashOptions crash = crash_decode().options(nullptr, k.command);
    s.crash = &crash;
    return term_put_monitor(terms().tabs().open_kept(k, s), k.command.empty() ? "Terminal" : k.title, focus);
}

void App::terms_belong() {
    for (Doc* d : terms().all()) TermTabs::kept_belongs(*d->term, session_folder(), keep_idle_s(cfg_));
}

// (A shell at its prompt that no folder brings back is not left to idle.)
void App::terms_stay() {
    if (!cfg_.term_keep) return;
    const bool comes_back = cfg_.restore && !session_folder().empty();
    std::string what;
    for (Doc* d : terms().all())
        if (comes_back || TermTabs::busy_with(*d->term, &what)) TermTabs::stay(*d->term);
}

// A session's terminals: those still running, joined; else a shell in each
// folder (one gone: the project's); then what else was left running with
// this folder open (a build). In the split along the bottom, the keyboard
// left where it is.
void App::term_restore(const std::vector<std::string>& dirs, const std::vector<std::string>* ids, const std::vector<std::string>& names, bool shells) {
    std::vector<KeptInfo> left;
    if (ids && terms_keep()) {
        left = kept_list();
        std::erase_if(left, [&](const KeptInfo& k) { return k.joined || k.root != session_folder(); });
    }
    if (left.empty() && (dirs.empty() || !shells)) return;
    Pane* const from = pane_;
    const std::string* root = panel_root();
    const auto named = [&](Doc* d, size_t i) {
        if (d && i < names.size() && !names[i].empty()) term_name(*d, names[i]);
    };
    for (size_t i = 0; i < dirs.size(); ++i) {
        if (const auto k = std::ranges::find(left, ids && i < ids->size() ? (*ids)[i] : std::string(), &KeptInfo::id); k != left.end()) {
            named(find_doc_any(term_join(*k, false)), i);
            left.erase(k);
        } else if (shells) {
            const std::string& dir = dirs[i];
            const std::vector<Doc*> before = terms().all();
            TermDock::enter(*this, true, is_remote(dir) || fs_kind(dir) == 2 ? dir : root ? *root : default_workdir());
            for (Doc* d : terms().all())
                if (std::ranges::find(before, d) == before.end()) named(d, i);
        }
    }
    for (const KeptInfo& k : left) term_join(k, false);
    if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == from; })) focus_pane(from);
    dirty_ = true;
}

// ---------------------------------------------------------------- a terminal's name

// "Rename the terminal…": the name typed stays on its tab whatever its
// program calls itself, and comes back with the session; an empty one lets
// the program name it again.
void App::term_rename() {
    const Doc& d = *pane_->doc;
    if (!d.term) return notify("Show the terminal to rename in front first", 1);
    find_choose(kFindInput, "Name of the terminal (empty: as its program calls it)", d.title, [this, id = d.id](const std::string& typed) {
        Doc* const t = find_doc_any(id);
        if (t && t->term) term_name(*t, typed);
    });
}

void App::term_name(Doc& d, const std::string& name) {
    std::string kept;
    for (const char c : name) kept += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;  // (one line of the session's, and of the tab bar's)
    kept = str_trim(kept, " ");
    const std::string own = d.title_own.empty() ? d.title : d.title_own;
    d.title = kept.empty() ? own : kept;
    d.title_own = kept.empty() ? std::string() : own;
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
    std::shared_ptr<TermView> v = terms().tabs().open(s, &err);
    if (!v) return notify("Cannot follow " + path + ": " + err, 1);
    const size_t at = std::min(pane_->tab + 1, pane_->docs.size());
    Doc* d = add_doc(at);
    d->title = remote ? s.title + " (" + hop_label(host) + ")" : s.title;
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
    const u64 id = term_open(dir, command, title, {}, false, {}, nullptr, false);  // (what started it, a debugger, goes with blit: so does it)
    bool editing_still = false;
    for (const std::unique_ptr<Pane>& p : panes_) editing_still |= p.get() == editing;
    focus_pane(editing_still ? editing : panes_.front().get());
    return id;
}

bool App::serial_lines_busy() const { return const_cast<App*>(this)->terms().lines_busy(); }

BLIT_COMMANDS(Terminals, 1000) {
    cmds.own("Show or hide the terminal", {key(SDLK_GRAVE, ctl())}, [this] { term_toggle(); }).state = [this] { return dock_pane() ? 1 : 0; };
    cmds.own("New terminal", {key(SDLK_GRAVE, ctl() | kS)}, [this] { term_new(); });
    cmds.own("New terminal on this machine", {}, [this] { term_new_here(); });
    cmds.own("Rename the terminal\xE2\x80\xA6", {}, [this] { term_rename(); });
    cmds.own("Open the Python console", {}, [this] { py_console(true); });
    cmds.own("Send the lines to the Python console", {}, [this] { py_send_lines(); });
    cmds.own("Show the kept terminals", {}, [this] { kept_terms().open(); });
    cmds.own("Open the terminal's lines as text", {}, [this] { terms().lines_tab(); });
    cmds.own("Read the terminal's report as problems", {}, [this] { terms().report_problems(); });
    cmds.own("Follow the file as it grows", {}, [this] { term_follow(); });
    cmds.in_term("Go to the previous prompt", also({key(SDLK_UP, kP)}, {key(SDLK_UP, kP | kS)}), [this] { terms().prompt(-1); });
    cmds.in_term("Go to the next prompt", also({key(SDLK_DOWN, kP)}, {key(SDLK_DOWN, kP | kS)}), [this] { terms().prompt(1); });
    cmds.in_term("Select the command's output", mac_keys() ? std::vector<Chord>{key(SDLK_A, kP | kS)} : std::vector<Chord>{}, [this] { terms().select_output(); });
    cmds.own("Fold the command's output (or show it again)", {}, [this] { terms().fold(); });
    cmds.own("Fold the terminal's long outputs", {}, [this] { terms().fold_long(); });
    cmds.own("Show the terminal's folded outputs", {}, [this] { terms().unfold_all(); });
    cmds.own("Filter the command's output\xE2\x80\xA6", {}, [this] { terms().filter(); });
    cmds.own("Pin the command's output", {}, [this] { terms().pin(); });
    cmds.own("Compare the command's output with the pinned one", {}, [this] { terms().compare_pinned(); });
    cmds.own("Copy mode in the terminal (Vim's keys over its lines)", {}, [this] { term_copy_mode(); });
    cmds.own("Broadcast typing to this terminal (on or off)", {}, [this] { terms().broadcast(0); });
    cmds.renamed("Broadcast typing to this terminal (or stop)", "Broadcast typing to this terminal (on or off)");
    cmds.own("Broadcast typing to every terminal", {}, [this] { terms().broadcast(1); });
    cmds.own("Stop broadcasting typing", {}, [this] { terms().broadcast(-1); });
    cmds.own("Send the lines to the terminal", {}, [this] { term_send_lines(); });
}

}  // namespace blit

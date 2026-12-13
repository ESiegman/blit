// One blit takes the files (instance.hpp): those a later `blit` hands
// over, and folders dropped on the window or opened from the Finder; a
// script's asks through its socket (blit --remote-*: a command, Lua, the
// state as JSON), and stdin's text in a tab.

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appfpgaresults.hpp"
#include "applua.hpp"
#include "json.hpp"
#include "netlog.hpp"
#include "vim.hpp"
#include "scripthooks.hpp"
#include "notify.hpp"
#include "remote.hpp"
#include "wake.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif

namespace blit {

void App::instance_start() {
    if (!win_ && !std::getenv("BLIT_INSTANCE_SOCKET")) return;  // (a scripted run takes nothing from anyone, but for the tests' own socket)
    instance_ = std::make_unique<InstanceServer>();
    const bool listening = instance_->start([this](InstanceAsk ask) {
        {
            std::lock_guard lock(instance_mu_);
            instance_in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    });
    if (!listening) instance_.reset();  // (another blit of this program has the socket: this one is on its own)
}

// Its asker told that blit is done with its files.
static void instance_answer(InstanceAsk& ask) {
    if (ask.done) ask.done();
    else InstanceServer::answer(ask.fd, "done\n");
}

// EDITOR in a terminal on another machine (blit-agent --edit there): its
// files open here as `blit -w` would open them, and the agent is told when
// their tabs are closed. Taken in scripted runs too (instance_start is not).
void App::instance_remote_edits() {
    // (A notification of the system's that was clicked: its tab brought to the front, as a later `blit`'s ask is: notify.hpp.)
    system_notify_on_click([this](u64 doc) {
        InstanceAsk ask;
        ask.focus_doc = doc;
        {
            std::lock_guard lock(instance_mu_);
            instance_in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    });
    Remote::set_edit_notify([this](const std::string& host, u32 edit, std::vector<std::string> files) {
        InstanceAsk ask;
        for (const std::string& f : files)
            if (!f.empty() && f[0] == '/') ask.files.push_back({remote_path(host, f)});
        ask.wait = true;
        ask.done = [host, edit] {
            if (const std::shared_ptr<Remote> r = Remote::get(host)) r->edited(edit);
        };
        {
            std::lock_guard lock(instance_mu_);
            instance_in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    });
}

void App::instance_stop() {
    if (instance_) instance_->stop();
    std::lock_guard lock(instance_mu_);
    for (InstanceAsk& ask : instance_in_) instance_answer(ask);
    instance_in_.clear();
    for (InstanceAsk& ask : instance_waits_) instance_answer(ask);  // (blit going: their editor is done)
    instance_waits_.clear();
}

// A file at a line (and column), or a folder to work in. False when it could
// not be opened.
bool App::open_place(const OpenAsk& f) {
    if (f.path.empty()) return false;
    if (!is_remote(f.path)) {
        if (struct stat st; ::stat(f.path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            if (!project_open(full_path(f.path)) && !panel_px()) panel_toggle();  // (the folder, shown)
            dirty_ = true;
            return true;
        }
    }
    if (!open_path(f.path.c_str())) return false;
    if (f.line > 0) show_place(f.line - 1, f.col > 0 ? f.col - 1 : 0);
    return true;
}

void App::instance_take() {
    std::vector<InstanceAsk> asks;
    {
        std::lock_guard lock(instance_mu_);
        asks.swap(instance_in_);
    }
    const u64 term = pane_ && pane_->doc && pane_->doc->term ? pane_->doc->id : 0;  // (EDITOR run in it, most likely)
    for (InstanceAsk& ask : asks) {
        if (ask.remote) {  // a script's: answered with its JSON, the window left where it is
            InstanceServer::answer(ask.fd, (remote_answer(ask) + "\n").c_str());
            continue;
        }
        if (ask.focus_doc) {  // a notification clicked: its tab
            Pane* where = nullptr;
            size_t at = 0;
            if (find_doc(ask.focus_doc, &where, &at)) {
                focus_pane(where);
                tab_show(at);
            }
        }
        ask.term = term;
        if (!ask.compare.empty()) {  // (git's difftool or mergetool: the tab it makes, waited on)
            std::vector<std::string> paths;
            for (const OpenAsk& f : ask.files) paths.push_back(f.path);
            ask.wait_doc = compare_open(ask.compare, paths);
            if (ask.wait && ask.wait_doc) instance_waits_.push_back(std::move(ask));
            else instance_answer(ask);
            continue;
        }
        bool any = false;
        for (const OpenAsk& f : ask.files) any = open_place(f) || any;
        if (ask.has_text) text_new(ask.text), any = true;
        if (ask.wait && any) instance_waits_.push_back(std::move(ask));
        else instance_answer(ask);  // (one that did not wait has had its answer)
    }
    if (!asks.empty() && std::ranges::all_of(asks, [](const InstanceAsk& a) { return a.remote; })) return;
    if (win_) {
        if (SDL_GetWindowFlags(win_) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(win_);
        SDL_RaiseWindow(win_);
#if defined(__APPLE__)
        blit_mac_activate();
#endif
    }
    dirty_ = true;
}

// An asker waits until none of its files is open in a tab any more.
void App::instance_check_waits() {
    std::erase_if(instance_waits_, [&](InstanceAsk& ask) {
        if (ask.wait_doc && find_doc(ask.wait_doc)) return false;
        for (const OpenAsk& f : ask.wait_doc ? std::vector<OpenAsk>{} : ask.files) {
            Pane* where = nullptr;
            size_t at = 0;
            if (find_open(is_remote(f.path) ? f.path : full_path(f.path), &where, &at)) return false;
        }
        // (The terminal whose program asked: the keyboard back to it, its
        // program going on, as an editor in that terminal would have left it.)
        Pane* where = nullptr;
        size_t at = 0;
        if (ask.term && find_doc(ask.term, &where, &at)) {
            focus_pane(where);
            tab_show(at);
        }
        instance_answer(ask);
        return true;
    });
}

// `blit` in a terminal: a link to this program in a folder on the PATH,
// /usr/local/bin when it may be written to, ~/.local/bin otherwise.
void App::install_command() {
    const std::string self = program_path();
    const char* home = std::getenv("HOME");
    if (self.empty() || !home || !*home) {
        notify("blit cannot tell where it is: no command made", kError);
        return;
    }
    std::string dir = "/usr/local/bin";
    if (::access(dir.c_str(), W_OK) != 0) {
        dir = std::string(home) + "/.local";
        ::mkdir(dir.c_str(), 0755);
        dir += "/bin";
        ::mkdir(dir.c_str(), 0755);
    }
    const std::string dest = dir + "/blit";
    std::string shown = dest;
    if (shown.starts_with(home)) shown = "~" + shown.substr(std::strlen(home));
    if (struct stat st; ::lstat(dest.c_str(), &st) == 0) {
        if (!S_ISLNK(st.st_mode)) {
            notify("There is a file at " + shown + " already: it was left as it is", kWarn);
            return;
        }
        char was[4096];
        const ssize_t n = ::readlink(dest.c_str(), was, sizeof was - 1);
        if (n > 0 && std::string_view(was, static_cast<size_t>(n)) == self) {
            notify("The blit command is there already: " + shown);
            return;
        }
        ::unlink(dest.c_str());
    }
    if (::symlink(self.c_str(), dest.c_str()) != 0) {
        notify("No blit command: " + shown + ": " + std::strerror(errno), kError);
        return;
    }
    bool on_path = false;
    if (const char* path = std::getenv("PATH")) {
        std::string_view rest = path;
        while (!rest.empty() && !on_path) {
            const size_t colon = rest.find(':');
            on_path = rest.substr(0, colon) == dir;
            rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
        }
    }
    if (on_path) notify("blit in a terminal now opens files here (" + shown + ")");
    else notify("Made " + shown + "; its folder is not on the PATH blit was started with: add it in your shell's settings", kWarn);
}

// ---------------------------------------------------------------- stdin's text, and scripts' asks (instance.hpp)

// A new tab with the text in it, never saved: closing it asks, as an
// untitled file's does.
void App::text_new(const std::string& text) {
    if (Pane* to = open_target(); to && to != pane_) focus_pane(to);
    Doc* d = add_doc(pane_->tab + 1);
    tab_show(pane_->tab + 1);
    if (!text.empty()) {
        d->ed.replace(0, 0, text);
        d->ed.move_to(0, false);
    }
    pane_->target_y = pane_->scroll_y = 0;
    dirty_ = true;
}

namespace {

// A Lua value as JSON (tables to 8 deep: a list where it is one, else an
// object of its string keys).
void lua_json(lua_State* L, int i, json::Writer& w, int depth = 0) {
    i = lua_absindex(L, i);
    switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: w.value(static_cast<bool>(lua_toboolean(L, i))); return;
        case LUA_TNUMBER:
            if (lua_isinteger(L, i)) w.value(static_cast<i64>(lua_tointeger(L, i)));
            else w.value(static_cast<double>(lua_tonumber(L, i)));
            return;
        case LUA_TSTRING: {
            size_t n = 0;
            const char* p = lua_tolstring(L, i, &n);
            w.value(std::string_view(p, n));
            return;
        }
        case LUA_TTABLE: {
            if (depth > 8 || !lua_checkstack(L, 4)) {
                w.null();
                return;
            }
            const lua_Unsigned n = lua_rawlen(L, i);
            if (n > 0) {
                w.begin_array();
                for (lua_Unsigned k = 1; k <= n; ++k) {
                    lua_rawgeti(L, i, static_cast<lua_Integer>(k));
                    lua_json(L, -1, w, depth + 1);
                    lua_pop(L, 1);
                }
                w.end_array();
                return;
            }
            w.begin_object();
            lua_pushnil(L);
            while (lua_next(L, i)) {
                if (lua_type(L, -2) == LUA_TSTRING) {
                    size_t kn = 0;
                    const char* k = lua_tolstring(L, -2, &kn);
                    w.key(std::string_view(k, kn));
                    lua_json(L, -1, w, depth + 1);
                }
                lua_pop(L, 1);
            }
            w.end_object();
            return;
        }
        default: w.null(); return;
    }
}

}  // namespace

// What blit is like now, for a script: the folder, the files open (each
// split's), the one in front and its cursor, what is working.
std::string App::remote_state_json() {
    json::Writer w;
    w.begin_object();
    w.member("ok", true);
    const std::string* root = panel_root();
    w.member("folder", root ? *root : std::string());
    w.key("files").begin_array();
    for (size_t pi = 0; pi < panes_.size(); ++pi) {
        const Pane& p = *panes_[pi];
        for (size_t i = 0; i < p.docs.size(); ++i) {
            const Doc& d = *p.docs[i];
            w.begin_object();
            w.member("path", d.ed.path);
            if (!d.title.empty()) w.member("title", d.title);
            w.member("split", static_cast<u64>(pi));
            w.member("front", &p == pane_ && i == p.tab);
            w.member("modified", d.ed.modified());
            w.member("terminal", d.term != nullptr);
            w.end_object();
        }
    }
    w.end_array();
    const Doc& d = *pane_->doc;
    const u64 cur = std::min(d.ed.cursor(), d.ed.buf.size());
    const u64 line = d.ed.buf.line_of(cur);
    w.key("cursor").begin_object();
    w.member("path", d.ed.path);
    w.member("line", line + 1);
    w.member("col", cur - d.ed.buf.line_start(line) + 1);
    w.end_object();
    w.key("busy").begin_array();
    for (const std::string& b : busy_now()) w.value(b);
    w.end_array();
    w.key("jobs").begin_array();
    for (const JobItem& j : jobs_list()) w.value(j.what);
    w.end_array();
    w.end_object();
    return w.out;
}

// A script's ask through the instance socket (blit --remote-*), answered
// as a line of JSON: {"ok": true, ...} or {"ok": false, "error": why}.
std::string App::remote_answer(const InstanceAsk& ask) {
    auto failed = [](const std::string& why) {
        json::Writer w;
        w.begin_object().member("ok", false).member("error", why).end_object();
        return w.out;
    };
    if (!ask.query.empty()) {
        if (ask.query == "state") return remote_state_json();
        if (ask.query == "network") {
            json::Writer w;
            w.begin_object().member("ok", true).key("requests").begin_array();
            for (const NetRequest& r : net_log_entries()) w.begin_object().member("when_ms", r.when_ms).member("what", r.what).member("where", r.where).end_object();
            w.end_array().end_object();
            return w.out;
        }
        // What an agent may read of the editor, the debugger and the waves
        // (read only: nothing here changes anything). "waves:TIME" asks for
        // the shown signals at a time of the dump's, not the cursor's.
        const size_t colon = ask.query.find(':');
        const std::string name = ask.query.substr(0, colon), arg = colon == std::string::npos ? std::string() : ask.query.substr(colon + 1);
        if (name == "problems" || name == "diagnostics") {
            return R"({"ok":true,"files":)" + problems_json("*", arg) + "}";
        }
        if (name == "debug" || name == "fault" || name == "peripherals" || name == "live") return debug_agent_json(name);
        if (name == "waves") return wave_state_json(arg);
        if (name == "timing") {
            json::Writer w;
            w.begin_object().member("ok", true).member("paths", fpga_runs().timing_dump()).end_object();
            return w.out;
        }
        return failed("unknown query \"" + ask.query + "\" (state, network, problems, debug, fault, peripherals, live, waves, waves:TIME, timing)");
    }
    if (!ask.command.empty()) {
        if (ask.command.starts_with(":")) {  // an Ex command, as typed after ":"
            if (!cfg_.modal) return failed("Ex commands need Vim's modes (editor.modal)");
            vim_attach();
            vim_->ex(pane_->doc->ed, ask.command.substr(1));
            vim_after(Vim::kHandled);
        } else if (!command_run_named(ask.command)) {
            return failed("no command called \"" + ask.command + "\"");
        }
        json::Writer w;
        w.begin_object().member("ok", true).member("command", ask.command).end_object();
        dirty_ = true;
        return w.out;
    }
    if (!ask.eval.empty()) {
        // (Lua, as init.lua runs: the socket is this account's alone, and
        // so is what it runs. "return " is tried first, so that an
        // expression gives its value.)
        if (!script_ensure()) return failed("Lua could not be started");
        lua_State* L = script_->L;
        const int top = lua_gettop(L);
        std::string code = "return " + ask.eval;
        if (luaL_loadbufferx(L, code.data(), code.size(), "=remote", "t") != LUA_OK) {
            lua_pop(L, 1);
            if (luaL_loadbufferx(L, ask.eval.data(), ask.eval.size(), "=remote", "t") != LUA_OK) {
                const std::string why = lua_tostring(L, -1) ? lua_tostring(L, -1) : "cannot load";
                lua_settop(L, top);
                return failed(why);
            }
        }
        const size_t errors = script_->messages.size();
        if (!script_call(0, 1, "remote")) {
            const std::string why = script_ && script_->messages.size() > errors ? script_->messages.back() : std::string("error");
            if (script_ && script_->L) lua_settop(script_->L, top);
            return failed(why.substr(0, why.find("\nstack traceback:")));
        }
        json::Writer w;
        w.begin_object().member("ok", true).key("value");
        lua_json(L, -1, w);
        w.end_object();
        lua_settop(L, top);
        dirty_ = true;
        return w.out;
    }
    return failed("nothing asked");
}

}  // namespace blit

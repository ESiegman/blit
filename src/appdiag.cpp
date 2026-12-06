// What blit says about itself: the keys that shadow one another (the
// keys' conflict report), what it is doing and how much memory it holds
// (the self-diagnostics view), and what it has asked of the network.
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

#include "app.hpp"
#include "applua.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "keymap.hpp"
#include "notify.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "trust.hpp"
#include "utf8.hpp"

namespace blit {

bool vim_takes_ctrl(SDL_Keycode key, bool insert);  // (appvim.cpp)
bool map_key_of(const SDL_KeyboardEvent& k, MapKey* out);  // (applua.cpp)
SDL_KeyboardEvent press_of(const MapKey& m);

// A tab of text to read, made again in place when one of that title is
// already open (a report asked for twice is one tab).
void App::text_tab(const std::string& title, const std::string& text) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->read_only && p->docs[i]->title == title && p->docs[i]->ed.path.empty()) {
                Doc& d = *p->docs[i];
                d.ed.open_bytes({}, text);
                d.ed.mark_saved();
                focus_pane(p.get());
                tab_show(i);
                dirty_ = true;
                return;
            }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = true;
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    tab_show(pane_->tab + 1);
}

// ---------------------------------------------------------------- the keys' conflicts

namespace {

std::string modes_text(u8 modes) {
    std::string out;
    for (const auto& [bit, letter] : {std::pair{Keymaps::kNormal, 'n'}, {Keymaps::kInsert, 'i'}, {Keymaps::kVisual, 'v'}, {Keymaps::kPending, 'o'}, {Keymaps::kCommand, 'c'}})
        if (modes & bit) out += letter;
    return out;
}

std::string who(const std::string& owner) { return owner.empty() ? std::string("init.lua") : "plugin " + owner; }

std::string where(const Keymaps::Map& m) {
    std::string w = m.context.empty() ? modes_text(m.modes) : "in " + m.context;
    if (m.buf) w += ", one buffer's";
    return w;
}

std::string what(const Keymaps::Map& m) {
    if (m.fn >= 0) return m.desc.empty() ? std::string("a function") : m.desc;
    return m.keys + (m.desc.empty() ? "" : "  (" + m.desc + ")");
}

}  // namespace

// Every binding that shadows another, by kind: the mappings (init.lua's,
// the plugins', a project's) against one another, against blit's commands
// and Vim's own keys, and the \ menu's keys.
std::string App::keys_conflict_text() {
    std::string out = "Key conflicts: what each binding below takes from another. (The one named first wins.)\n";
    size_t found = 0;
    auto section = [&](const char* title, const std::string& body) {
        if (body.empty()) return;
        out += "\n" + std::string(title) + "\n" + body;
        found += static_cast<size_t>(std::count(body.begin(), body.end(), '\n'));
    };
    std::vector<Keymaps::Map> maps;
    std::vector<Keymaps::Replaced> replaced;
    if (script_) maps = script_->maps.all(), replaced = script_->maps.replaced();
    // Mappings of the same keys made over one another (the later one is the one left).
    {
        std::string body;
        for (const Keymaps::Replaced& r : replaced)
            body += "  " + key_notation(r.lhs) + " (" + (r.context.empty() ? modes_text(r.modes) : "in " + r.context) + ")  " + who(r.now) + " over " + who(r.was) +
                    (r.was_desc.empty() ? "" : " (it was: " + r.was_desc + ")") + "\n";
        section("Mappings made over another's", body);
    }
    // A mapping that is the start of a longer one waits for the next key
    // (keys.timeout_ms) before it runs.
    {
        std::string body;
        for (const Keymaps::Map& a : maps)
            for (const Keymaps::Map& b : maps) {
                if (&a == &b || a.lhs.size() >= b.lhs.size() || a.context != b.context || (a.buf && b.buf && a.buf != b.buf)) continue;
                if (a.context.empty() && !(a.modes & b.modes)) continue;
                if (!std::equal(a.lhs.begin(), a.lhs.end(), b.lhs.begin())) continue;
                char ms[32];
                std::snprintf(ms, sizeof ms, "%g", static_cast<double>(cfg_.key_timeout_ms));
                body += "  " + key_notation(a.lhs) + " (" + where(a) + ", " + who(a.owner) + ") waits " + ms + " ms for " + key_notation(b.lhs) + " (" + who(b.owner) + ")\n";
            }
        section("Mappings that start longer ones", body);
    }
    // A mapping's first key that is one of blit's commands: the mapping has it first.
    {
        std::string body;
        for (const Keymaps::Map& m : maps) {
            const MapKey& k = m.lhs.front();
            if (k.kind == MapKey::kChar && !(k.mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd))) continue;
            const SDL_KeyboardEvent e = press_of(k);
            const std::vector<std::string> cmds = commands_with_key(e);
            if (cmds.empty()) continue;
            std::string names;
            for (const std::string& c : cmds) names += (names.empty() ? "" : ", ") + ("\"" + c + "\"");
            body += "  " + key_notation(m.lhs) + " (" + where(m) + ", " + who(m.owner) + ": " + what(m) + ") over blit's " + chord_text(e.key, e.mod) + ": " + names + "\n";
        }
        section("Mappings over blit's commands", body);
    }
    // Over Vim's own keys (with modes on): a character's command in Normal
    // mode, a Ctrl key Vim has.
    if (cfg_.modal) {
        std::string body;
        for (const Keymaps::Map& m : maps) {
            if (!m.context.empty() || m.lhs.size() != 1) continue;
            const MapKey& k = m.lhs.front();
            for (const auto& [bit, insert] : {std::pair{Keymaps::kNormal, false}, {Keymaps::kInsert, true}}) {
                if (!(m.modes & bit)) continue;
                bool vims = false;
                if (k.kind == MapKey::kChar && k.mods == MapKey::kCtrl) vims = vim_takes_ctrl(static_cast<SDL_Keycode>(k.ch), insert);
                else if (!insert && k.kind == MapKey::kChar && !k.mods && k.ch > ' ' && k.ch < 127 && !std::strchr("\\_", static_cast<char>(k.ch)))
                    vims = true;  // (in Normal mode nearly every character is one of Vim's commands)
                if (vims) body += "  " + key_notation(m.lhs) + " (" + (insert ? "Insert" : "Normal") + " mode, " + who(m.owner) + ": " + what(m) + ") over Vim's own " + key_notation(m.lhs) + "\n";
            }
        }
        section("Mappings over Vim's keys", body);
    }
    // The \ menu: the plugins' keys over blit's, and mappings that start with
    // the menu's key (the menu opens first: they never run).
    {
        const std::string body = leader_conflicts();
        section("The command menu (\\)", body);
    }
    // blit's own: two commands on one chord (one of them runs where the other is not handled).
    section("blit's commands sharing a chord", [&] {
        std::string body, all = command_clashes();
        for (size_t at = 0; at < all.size();) {
            size_t nl = all.find('\n', at);
            if (nl == std::string::npos) nl = all.size();
            body += "  " + all.substr(at, nl - at) + "\n";
            at = nl + 1;
        }
        return body;
    }());
    if (!found) out += "\nNo binding shadows another.\n";
    out += "\nContexts: blit.map(mode, keys, what, { context = \"terminal\" }) maps keys only where that has the keyboard (see the manual's Keys).\n";
    return out;
}

void App::keys_conflicts() { text_tab("Key conflicts", keys_conflict_text()); }

// ---------------------------------------------------------------- muting messages by kind

// A message's kind: its first line, numbers as #, a path (a word with a
// slash in it) and a quoted word as ..., so that "Built in 3.2 s" and
// "Built in 41 s" are one kind, as are two files' "x/y.c: saved".
std::string App::notify_kind(const std::string& text) {
    const std::string line = text.substr(0, text.find('\n'));
    std::string out;
    for (size_t i = 0; i < line.size() && out.size() < 100;) {
        const char c = line[i];
        if (c >= '0' && c <= '9') {
            while (i < line.size() && ((line[i] >= '0' && line[i] <= '9') || ((line[i] == '.' || line[i] == ',') && i + 1 < line.size() && line[i + 1] >= '0' && line[i + 1] <= '9'))) ++i;
            out += '#';
            continue;
        }
        if (c == '"' || c == '\'') {
            const size_t close = line.find(c, i + 1);
            if (close != std::string::npos && close - i < 80) {
                out += c, out += "...", out += c;
                i = close + 1;
                continue;
            }
        }
        if (c != ' ') {
            const size_t end = std::min(line.find(' ', i), line.size());
            const std::string_view word(line.data() + i, end - i);
            if (word.find('/') != std::string_view::npos && word.size() > 1) {
                out += "...";
                if (word.back() == ':' || word.back() == ',') out += word.back();
                i = end;
                continue;
            }
        }
        out += c;
        ++i;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Muted: its kind is one of notify.muted, or it starts with one of them
// ("Git:" mutes every message that starts so).
bool App::notify_muted(const std::string& text) const {
    if (cfg_.notify_muted.empty()) return false;
    const std::string kind = notify_kind(text);
    for (const std::string& m : cfg_.notify_muted)
        if (!m.empty() && (kind == m || text.starts_with(m))) return true;
    return false;
}

// Kept in the settings (init.lua's notify.muted), as the settings screen keeps one.
void App::notify_mute(const std::string& kind, bool mute) {
    if (kind.empty()) return;
    ConfigValue v;
    v.kind = ConfigValue::kList;
    v.list = cfg_.notify_muted;
    std::erase(v.list, kind);
    if (mute) v.list.push_back(kind);
    settings_write("notify.muted", &v);
    if (script_) std::erase_if(script_->toasts, [&](const ScriptUi::Toast& t) { return mute && !t.act && notify_kind(t.text) == kind; });
    keep_message(mute ? "Muted messages like \"" + kind + "\" (they stay in the messages' history; Unmute messages\xE2\x80\xA6 brings them back)" : "Unmuted messages like \"" + kind + "\"");
    dirty_ = true;
}

// The kinds of the messages kept, newest first, to mute one.
void App::mute_choose() {
    std::vector<std::string> kinds;
    if (script_)
        for (size_t i = script_->messages.size(); i-- > 0 && kinds.size() < 60;) {
            const std::string k = notify_kind(script_->messages[i]);
            if (!k.empty() && std::ranges::find(kinds, k) == kinds.end() && std::ranges::find(cfg_.notify_muted, k) == cfg_.notify_muted.end()) kinds.push_back(k);
        }
    if (kinds.empty()) return notify("No messages to mute yet");
    find_choose_item("Mute messages like", kinds, [this, kinds](int i) {
        if (i >= 0 && static_cast<size_t>(i) < kinds.size()) notify_mute(kinds[static_cast<size_t>(i)], true);
    });
}

void App::unmute_choose() {
    const std::vector<std::string> kinds = cfg_.notify_muted;
    if (kinds.empty()) return notify("No kind of message is muted");
    find_choose_item("Unmute messages like", kinds, [this, kinds](int i) {
        if (i >= 0 && static_cast<size_t>(i) < kinds.size()) notify_mute(kinds[static_cast<size_t>(i)], false);
    });
}

// A right click on a message: a menu to mute its kind (or see them all).
bool App::toast_menu(const SDL_MouseButtonEvent& b) {
    if (!script_ || b.button != SDL_BUTTON_RIGHT) return false;
    const int x = static_cast<int>(b.x * density_), y = static_cast<int>(b.y * density_);
    for (size_t i = script_->toasts.size(); i-- > 0;) {
        const ScriptUi::Toast& t = script_->toasts[i];
        if (t.w <= 0 || x < t.x || x >= t.x + t.w || y < t.y || y >= t.y + t.h) continue;
        const std::string kind = notify_kind(t.text);
        std::vector<ContextItem> items;
        items.push_back({"Mute messages like this", {}, [this, kind] { notify_mute(kind, true); }});
        items.push_back({"Show the messages", {}, [this] { messages_show(); }});
        context_open("toast", x, y, std::move(items));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- trusting a folder

namespace {

// A cloned folder's own files that wait for it to be trusted, those it has.
std::vector<std::string> held_files(const std::string& dir) {
    std::vector<std::string> out;
    for (const char* f : {".blit/init.lua", ".blit/local.lua", ".blit/env", ".blit/run.json", ".blit/tasks.json"})
        if (fs_kind(dir + "/" + f) == 1) out.emplace_back(f);
    return out;
}

}  // namespace

// Asked once a run, in a message with a button (nothing waits on it): its
// files stay as they are until Trust is pressed; closing it is "not now".
void App::trust_offer(const std::string& dir) {
    const std::string top = folder_work_tree(dir).empty() ? dir : folder_work_tree(dir);
    if (folder_trust_asked(top)) return;
    folder_trust_later(top);
    const std::vector<std::string> files = held_files(dir);
    if (files.empty()) return;
    std::string list;
    for (const std::string& f : files) list += (list.empty() ? "" : ", ") + f;
    notify_act(top + " came from elsewhere (it has a git remote), so its own files wait until you trust it: " + list +
                   ". Not now: close this (\"Trust this folder\" in the command search asks again).",
               kWarn, "Trust", [this, top] { trust_folder(top); });
}

// Trusted: remembered (trust.hpp), and its files read now.
void App::trust_folder(const std::string& dir) {
    const std::string top = folder_work_tree(dir).empty() ? dir : folder_work_tree(dir);
    folder_trust(top);
    project_env_forget(top);
    if (const std::string* root = panel_root(); root && (*root == top || root->starts_with(top + "/"))) {
        project_env_forget(*root);
        project_lua_.clear();
        if (script_) project_script(*root);
    }
    build_changed();
    notify("Trusted " + top + ": its .blit files run from now on");
}

void App::trust_here() {
    const std::string* root = panel_root();
    if (!root || root->empty() || is_remote(*root)) return notify("Open a folder of this machine first", kWarn);
    if (!folder_held_back(*root)) return notify(*root + (folder_from_elsewhere(*root) ? " is trusted already" : " is your own (no git remote): its files run as they are"));
    trust_folder(*root);
}

// .blit/local.lua is the user's own, for this machine: offered to be kept
// out of git (a line in .blit/.gitignore) when git would commit it.
void App::local_ignored_check(const std::string& dir) {
    if (folder_work_tree(dir).empty()) return;
    script_run({"git", "check-ignore", "-q", ".blit/local.lua"}, dir, [this, dir](int code, const std::string&, const std::string&) {
        if (code != 1) return;  // (0: ignored; else not git's to say)
        notify_act(dir + "/.blit/local.lua is not ignored by git: it would be committed with the project", kWarn, "Ignore it", [this, dir] {
            std::string was, err;
            fs_read(dir + "/.blit/.gitignore", &was);
            if (!was.empty() && !was.ends_with("\n")) was += "\n";
            if (!fs_write(dir + "/.blit/.gitignore", was + "local.lua\n", &err)) return notify("Could not write .blit/.gitignore: " + err, kError);
            notify("local.lua is in .blit/.gitignore now");
        });
    });
}

// Made with a line on what it is, and .blit/.gitignore made to leave it out.
void App::local_settings_open() {
    const std::string* root = panel_root();
    if (!root || root->empty() || is_remote(*root)) return notify("Open a folder of this machine first", kWarn);
    const std::string dir = *root + "/.blit", file = dir + "/local.lua";
    std::string err;
    if (fs_kind(file) != 1) {
        if (!fs_mkdirs(dir, &err) ||
            !fs_write(file, "-- This project's settings for you alone (kept out of git: .blit/.gitignore). Read after .blit/init.lua, over it.\n-- blit.opt.editor.tab_width = 4\n", &err))
            return notify("Could not make " + file + ": " + err, kError);
        std::string ignore;
        fs_read(dir + "/.gitignore", &ignore);
        if (ignore.find("local.lua") == std::string::npos) {
            if (!ignore.empty() && !ignore.ends_with("\n")) ignore += "\n";
            fs_write(dir + "/.gitignore", ignore + "local.lua\n", &err);
        }
    }
    open_path(file.c_str());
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
        return failed("unknown query \"" + ask.query + "\" (state, network)");
    }
    if (!ask.command.empty()) {
        if (ask.command.starts_with(":")) {  // an Ex command, as typed after ":"
            if (!cfg_.modal) return failed("Ex commands need Vim's modes (editor.modal)");
            vim_attach();
            vim_.ex(pane_->doc->ed, ask.command.substr(1));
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

// ---------------------------------------------------------------- jobs, and the system's notifications of them

void App::job_notify(const std::string& title, const std::string& body, u64 doc, u64 started_ns) {
    if (front_ || cfg_.notify_job_seconds <= 0) return;
    if (started_ns && static_cast<double>(now_ns() - started_ns) * 1e-9 < static_cast<double>(cfg_.notify_job_seconds)) return;
    if (notify_missing().empty()) system_notify(title, body, doc);
}

// What is working in the background that can be stopped from here, and
// the rest of what is working (busy_now's words), which cannot.
std::vector<App::JobItem> App::jobs_list() {
    std::vector<JobItem> out;
    if (build_live()) out.push_back({"A task or run (the Build tab's)", [this] { build_stop(); }});
    if (debugui_ && debug_running()) out.push_back({"A debug session", [this] { debug_command("stop"); }});
    if (prof_busy()) out.push_back({"A profile recording", [this] { prof_stop(); }});
    if (script_ && script_->jobs && script_->jobs->running() > 0)
        out.push_back({"Programs the plugins (and blit's own errands) run: " + std::to_string(script_->jobs->running()), [this] {
                           if (script_ && script_->jobs) script_->jobs->stop_all();
                       }});
    for (const std::string& b : busy_now())
        if (b != "build" && b != "profile") out.push_back({"Working: " + b, nullptr});
    return out;
}

void App::jobs_cancel_choose() {
    std::vector<JobItem> all = jobs_list();
    std::erase_if(all, [](const JobItem& j) { return !j.cancel; });
    if (all.empty()) return notify("Nothing in the background that can be stopped");
    std::vector<std::string> names;
    for (const JobItem& j : all) names.push_back("Stop: " + j.what);
    find_choose_item("Stop a background job", names, [all](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size()) all[static_cast<size_t>(i)].cancel();
    });
}

}  // namespace blit

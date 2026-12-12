// What blit says about itself: the keys that shadow one another (the
// keys' conflict report), what it is doing and how much memory it holds
// (the self-diagnostics view), and what it has asked of the network.
#include <SDL3/SDL.h>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#endif

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <set>
#include <thread>

#include "app.hpp"
#include "applua.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "json.hpp"
#include "keymap.hpp"
#include "lsp.hpp"
#include "netlog.hpp"
#include "notify.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "spawn.hpp"
#include "trust.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wake.hpp"

extern char** environ;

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
    d->read_only = d->report = d->no_numbers = true;  // (a report: read as one)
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
    // The desktop's and the input method's keys over blit's (GNOME's workspaces, IBus's emoji).
    section("The desktop's keys (blit never sees these)", desktop_key_clashes());
    if (!found) out += "\nNo binding shadows another.\n";
    out += "\nTo give a command other keys, or none: blit.keys[\"Show Build\"] = \"<C-S-y>\" (or false) in init.lua.\n";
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

// What of a folder's own waits for it to be trusted (trust.hpp), what it
// has of it, as the message says it. Any thread: a folder on another
// machine is looked at there.
std::vector<std::string> held_files(const std::string& dir) {
    std::vector<std::string> out;
    const bool here = !is_remote(dir);
    auto is_file = [&](const std::string& rel) { return fs_kind(dir + "/" + rel) == 1; };
    for (const char* f : {".blit/init.lua", ".blit/local.lua", ".blit/env", ".blit/run.json", ".blit/tasks.json"})
        if ((here || (std::string_view(f) != ".blit/init.lua" && std::string_view(f) != ".blit/local.lua")) && is_file(f)) out.emplace_back(f);
    if (is_file(".vscode/tasks.json") || is_file(".vscode/launch.json")) out.emplace_back(".vscode's tasks");
    for (const char* v : {".venv", "venv"})
        if (is_file(std::string(v) + "/bin/python")) {
            out.push_back(std::string(v) + "'s Python");
            break;
        }
    for (const char* f : {".gdbinit", ".lldbinit"})
        if (is_file(f)) out.emplace_back(f);
    // (Its git's: hooks it would run, and programs its own settings name.)
    if (const std::string top = folder_work_tree(dir); here && !top.empty()) {
        bool hooks = false;
        for (const DirEntry& e : list_dir(top + "/.git/hooks")) hooks |= !e.dir && !e.name.ends_with(".sample");
        std::string config;
        bool runs = false;
        if (fs_read(top + "/.git/config", &config, 1u << 20)) {
            for (char& c : config) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const char* k : {"fsmonitor", "hookspath", "pager", "sshcommand", "askpass", "helper", "textconv", "external", "driver", "clean", "smudge", "process", "program",
                                  "uploadpack", "receivepack", "editor", "gitproxy"})
                runs |= config.find(k) != std::string::npos;
        }
        if (hooks) out.emplace_back("its git hooks");
        if (runs) out.emplace_back("programs its .git/config names");
    }
    return out;
}

std::string listed(const std::vector<std::string>& files) {
    std::string list;
    for (size_t i = 0; i < files.size(); ++i) list += (i == 0 ? "" : i + 1 == files.size() ? " and " : ", ") + files[i];
    return list;
}

// The start of a file, for the box that asks: what it would run.
std::string file_head(const std::string& path) {
    std::string text;
    if (!fs_read(path, &text, 4096)) return {};
    std::string out;
    int lines = 0;
    for (size_t at = 0; at < text.size() && lines < 12; ++lines) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        out += "    " + text.substr(at, std::min<size_t>(nl - at, 100)) + "\n";
        at = nl + 1;
        if (lines == 11 && at < text.size()) out += "    \xE2\x80\xA6\n";
    }
    return out;
}

}  // namespace

// Once a folder is the one worked in: one not trusted (or whose .blit files
// changed since it was) that has something of its own that waits is
// offered, in a message (nothing waits on it). A folder on another machine
// is looked at there first, on a thread.
void App::trust_check(const std::string& dir) {
    if (dir.empty()) return;
    const std::string top = trust_top(dir);
    if (folder_trust_asked(top)) return;
    if (!is_remote(dir)) return trust_offer(dir, held_files(dir));
    folder_trust_later(top);  // (asked once, whatever the thread finds)
    copy_thread([this, dir](std::stop_token) {
        std::vector<std::string> files = folder_held_back(dir) || !folder_scripts_ok(dir) ? held_files(dir) : std::vector<std::string>{};
        std::lock_guard lock(later_mu_);
        later_.push_back([this, dir, files = std::move(files)] {
            if (const std::string* root = panel_root(); root && *root == dir) trust_offer(dir, files, true);
        });
        post_wake(Wake::kRemote);
    });
}

// Asked once a run, in a message with a button that opens a box saying what
// would run, with Trust and Not now: nothing is trusted by a click on the
// message itself. Letting it go is "not now".
void App::trust_offer(const std::string& dir, const std::vector<std::string>& found, bool looked) {
    const std::string top = trust_top(dir);
    if (!looked && folder_trust_asked(top)) return;
    const bool held = folder_held_back(dir);
    std::vector<std::string> files = found;
    if (!held) {
        if (folder_scripts_ok(dir)) return;
        // (Trusted, but its .blit/init.lua or .blit/env changed since: those.)
        std::erase_if(files, [](const std::string& f) { return f != ".blit/init.lua" && f != ".blit/env"; });
    }
    folder_trust_later(top);
    if (files.empty()) return;
    const std::string text = held ? top + " is not trusted, so blit runs none of its own files: " + listed(files) +
                                        ". Trust\xE2\x80\xA6 shows them, with Trust and Not now (\"Trust this folder\" in the command search asks again)."
                                  : dir + "/" + listed(files) + " changed since you trusted the folder, so it waits. Trust\xE2\x80\xA6 shows it, with Trust and Not now.";
    notify_act(text, kWarn, "Trust\xE2\x80\xA6", [this, dir, files] { trust_ask(dir, files); });
}

// The box the message opens: what trusting the folder would let run, the
// start of its .blit/init.lua and .blit/env shown; Trust or Not now.
void App::trust_ask(const std::string& dir, const std::vector<std::string>& files) {
    const std::string top = trust_top(dir);
    const bool held = folder_held_back(dir);
    std::string asked = held ? "Trust " + top + "?\n\nUntil you do, blit runs none of its own files. Trusting it lets these run, now and from now on:\n\n"
                             : "Trust " + dir + "'s changed files?\n\nThey changed since you trusted the folder (a pull, a checkout), and wait until you trust them:\n\n";
    for (const std::string& f : files) asked += "  " + f + "\n";
    for (const char* f : {".blit/init.lua", ".blit/env"})
        if (std::ranges::find(files, std::string(f)) != files.end())
            if (const std::string head = file_head(dir + "/" + f); !head.empty()) asked += "\n" + std::string(f) + ":\n" + head;
    asked += "\nTrust it only if you know where it came from: these can run any program as you.";
    if (!confirm(asked, "Trust", "Not now", false)) return;
    trust_folder(dir);
}

// Trusted: remembered (trust.hpp), the folder worked in's own .blit files
// as they are now with it, and what waited read now.
void App::trust_folder(const std::string& dir) {
    const std::string top = trust_top(dir);
    folder_trust(top);
    folder_scripts_approve(dir);
    project_env_forget(top);
    if (const std::string* root = panel_root(); root && (*root == top || root->starts_with(top + "/"))) {
        folder_scripts_approve(*root);
        project_env_forget(*root);
        project_lua_.clear();
        if (script_) project_script(*root);
    }
    build_changed();
    py_again(true);              // (its .venv's Python, now that it may be run)
    if (cfg_.git) git_->refresh();  // (git with the folder's own settings and hooks)
    notify("Trusted " + top + ": its own files run from now on");
}

void App::trust_here() {
    const std::string* root = panel_root();
    if (!root || root->empty()) return notify("Open a folder first", kWarn);
    if (!folder_held_back(*root) && folder_scripts_ok(*root)) return notify(*root + " is trusted already");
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
            (void)fs_write(dir + "/.gitignore", ignore + "local.lua\n", &err);  // (a convenience: local.lua is written either way)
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
            w.begin_object().member("ok", true).member("paths", timing_dump()).end_object();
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
    if (sweep_running()) out.push_back({"A parameter sweep", [this] { sweep_stop(); }});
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

// ---------------------------------------------------------------- the slow-operation log

void App::slow_note(const std::string& what, u64 ns) {
    const double ms = static_cast<double>(ns) * 1e-6;
    if (ms < static_cast<double>(cfg_.slow_ms)) return;
    if (slow_ops_.size() >= 200) slow_ops_.erase(slow_ops_.begin());
    const i64 when = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    slow_ops_.push_back({when, ms, what});
}

// An event taken in, timed: one that held the main thread past diag.slow_ms
// goes in the log, by what it was.
void App::handle_timed(const SDL_Event& e) {
    const u64 t0 = now_ns();
    handle(e);
    const u64 took = now_ns() - t0;
    if (static_cast<double>(took) * 1e-6 < static_cast<double>(cfg_.slow_ms)) return;
    std::string what;
    switch (e.type) {
        case SDL_EVENT_KEY_DOWN: what = "the key " + chord_text(e.key.key, e.key.mod); break;
        case SDL_EVENT_TEXT_INPUT: what = "typing \"" + std::string(e.text.text ? e.text.text : "") + "\""; break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: what = "a click"; break;
        case SDL_EVENT_MOUSE_WHEEL: what = "scrolling"; break;
        case SDL_EVENT_MOUSE_MOTION: what = "the mouse moving"; break;
        case SDL_EVENT_DROP_FILE: what = "a file dropped"; break;
        default:
            if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) what = "the window changing";
            else if (e.type >= SDL_EVENT_USER) what = "a worker's news (wake " + std::to_string(e.user.code) + ")";
            else what = "an event (" + std::to_string(e.type) + ")";
            break;
    }
    slow_note(what, took);
}

// ---------------------------------------------------------------- the self-diagnostics view

// This process's resident memory, in bytes (0: not known here).
u64 resident_bytes() {
#if defined(__APPLE__)
    mach_task_basic_info info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) return info.resident_size;
    return 0;
#else
    std::string text;
    if (!fs_read("/proc/self/statm", &text, 4096)) return 0;
    unsigned long long size = 0, rss = 0;
    if (std::sscanf(text.c_str(), "%llu %llu", &size, &rss) != 2) return 0;
    return rss * static_cast<u64>(::sysconf(_SC_PAGESIZE));
#endif
}

// Its own memory: resident and not a file's pages mapped (which the system
// takes back as it needs; a large file opened is mostly those): the
// footprint Activity Monitor shows on a Mac, RssAnon + RssShmem on Linux.
u64 own_memory_bytes() {
#if defined(__APPLE__)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) return info.phys_footprint;
    return 0;
#else
    std::string text;
    if (!fs_read("/proc/self/status", &text, 65536)) return 0;
    u64 kb = 0;
    for (const char* key : {"RssAnon:", "RssShmem:"})
        if (const size_t at = text.find(key); at != std::string::npos) kb += std::strtoull(text.c_str() + at + std::strlen(key), nullptr, 10);
    return kb * 1024;
#endif
}

// The most it has been resident since it started (getrusage's).
u64 peak_resident_bytes() {
    rusage u{};
    if (::getrusage(RUSAGE_SELF, &u) != 0) return 0;
#if defined(__APPLE__)
    return static_cast<u64>(u.ru_maxrss);  // (bytes there)
#else
    return static_cast<u64>(u.ru_maxrss) * 1024;  // (KB here)
#endif
}

namespace {

std::string mb(u64 bytes) {
    char b[32];
    std::snprintf(b, sizeof b, bytes >= (10u << 20) ? "%.0f MB" : "%.1f MB", static_cast<double>(bytes) / (1 << 20));
    return b;
}

std::string clock_of(i64 ms) {
    const std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm tm{};
    char b[16] = "";
    if (::localtime_r(&t, &tm)) std::strftime(b, sizeof b, "%H:%M:%S", &tm);
    return b;
}

}  // namespace

std::string App::diag_text() {
    std::string out = "blit's own state\n\n";
    const u64 rss = resident_bytes();
    const u64 own = own_memory_bytes();
    out += "Memory in use (resident): " + (rss ? mb(rss) : std::string("not known here")) + (own ? ", its own " + mb(own) + " (the rest is files' pages, mapped)" : std::string()) + "\n";
    // (Each part's share, where it is cheap to know: estimates.)
    u64 text_bytes = 0;
    size_t docs = 0, terms = 0, pictures = 0, tables = 0, waves = 0, pdfs = 0, profiles = 0;
    std::set<const Doc*> seen;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (!seen.insert(d.get()).second) continue;
            ++docs;
            text_bytes += d->ed.buf.size();
            terms += d->term != nullptr;
            pictures += d->image != nullptr;
            tables += d->table != nullptr;
            waves += d->wave != nullptr;
            pdfs += d->pdf != nullptr;
            profiles += d->prof != nullptr;
        }
    out += "  open tabs: " + std::to_string(docs) + ", their text " + mb(text_bytes) + " (and as much again for undo, at most)\n";
    out += "  terminals: " + std::to_string(terms) + ", pictures: " + std::to_string(pictures) + ", PDFs: " + std::to_string(pdfs) + ", tables: " + std::to_string(tables) +
           ", waves: " + std::to_string(waves) + ", profiles: " + std::to_string(profiles) + "\n";
    if (script_ && script_->L) out += "  Lua (init.lua and plugins): " + mb(static_cast<u64>(lua_gc(script_->L, LUA_GCCOUNT, 0)) * 1024) + "\n";
    const std::vector<Lsp::ServerRow> servers = lsp_->server_rows();
    out += "  language servers: " + std::to_string(servers.size()) + " (programs of their own: their memory is theirs)\n";
    out += "\nWorking in the background (Stop a background job\xE2\x80\xA6 stops one):\n";
    const std::vector<JobItem> jobs = jobs_list();
    if (jobs.empty()) out += "  nothing\n";
    for (const JobItem& j : jobs) out += "  " + j.what + (j.cancel ? "  (can be stopped)" : "") + "\n";
    char limit[32];
    std::snprintf(limit, sizeof limit, "%g", static_cast<double>(cfg_.slow_ms));
    out += "\nSlow operations on the main thread (over diag.slow_ms, " + std::string(limit) + " ms), newest first:\n";
    if (slow_ops_.empty()) out += "  none\n";
    for (auto it = slow_ops_.rbegin(); it != slow_ops_.rend(); ++it) {
        char ms[32];
        std::snprintf(ms, sizeof ms, "%7.0f ms", it->ms);
        out += "  " + clock_of(it->when_ms) + "  " + ms + "  " + it->what + "\n";
    }
    out += "\nRequests to the network this run: " + std::to_string(net_log_entries().size()) + " (Show the network log)\n";
    return out;
}

void App::diag_show() { text_tab("blit's own state", diag_text()); }

// ---------------------------------------------------------------- the network log

std::string App::net_log_text() {
    std::string out =
        "What blit itself asked of the network this run, oldest first. blit sends no telemetry and has no account; the manual's \"The network\" says "
        "what each of these is and how to turn it off. (Kept across runs in " + cache_dir() + "/network.log.)\n\n";
    const std::vector<NetRequest> all = net_log_entries();
    if (all.empty()) out += "Nothing yet.\n";
    for (const NetRequest& r : all) out += clock_of(r.when_ms) + "  " + r.what + "  " + r.where + "\n";
    return out;
}

void App::net_log_show() { text_tab("Network log", net_log_text()); }

// ---------------------------------------------------------------- the language servers

std::string App::lsp_servers_text() {
    std::string out = "Language servers\n\n";
    const std::vector<Lsp::ServerRow> rows = lsp_->server_rows();
    if (rows.empty()) out += "None running.\n";
    for (const Lsp::ServerRow& r : rows) {
        out += r.shown + "  " + r.state + "  " + std::to_string(r.docs) + (r.docs == 1 ? " file" : " files") + ", " + std::to_string(r.errors) +
               (r.errors == 1 ? " error" : " errors") + "\n";
        out += "  project: " + r.root + "\n  program: " + r.program + "\n  log: " + Lsp::log_path(r.name) + "\n";
        const std::vector<std::pair<std::string, std::string>> bad = lsp_->fatal_files(r.shown);
        if (!bad.empty()) out += "  could not read " + std::to_string(bad.size()) + (bad.size() == 1 ? " file" : " files") + " whole (Show the files the language servers could not read)\n";
    }
    // (This machine's that went, by project: stopped by themselves, or would not start.)
    bool said = false;
    for (const Lsp::Down& d : lsp_->downs()) {
        if (d.crashed && !d.held && d.due) continue;  // (started again)
        if (!said) out += "\nStopped, or would not start (Restart this file's language server, or the status bar's mark, tries one again):\n";
        said = true;
        out += "  " + d.shown + "  " + (!d.crashed ? "would not start" : d.held ? "stopped " + std::to_string(d.at.size()) + " times, held back" : "stopped, starting again") +
               (d.why.empty() ? "" : " (" + d.why + ")") + "\n  project: " + d.root + "\n  log: " + Lsp::log_path(d.name) + "\n";
    }
    std::vector<std::string> failed = lsp_failed();
    std::erase_if(failed, [](const std::string& f) { return f.find('@') == std::string::npos; });  // (another machine's, by name: this one's are above)
    if (!failed.empty()) {
        out += "\nWould not start, or stopped working (Restart the language server tries them again):\n";
        for (const std::string& f : failed) out += "  " + f + "  log: " + Lsp::log_path(f.substr(0, f.find('@'))) + "\n";
    }
    out += "\nA server's log: Show a language server's log\xE2\x80\xA6  The file's own started again: Restart this file's language server. All of them: Restart the language server.\n";
    return out;
}

void App::lsp_servers_show() { text_tab("Language servers", lsp_servers_text()); }

// Each server running (and each that failed): its log, opened.
void App::lsp_servers_choose() {
    std::vector<std::string> names;
    for (const Lsp::ServerRow& r : lsp_->server_rows())
        if (std::ranges::find(names, r.name) == names.end()) names.push_back(r.name);
    for (const std::string& f : lsp_failed())
        if (const std::string n = f.substr(0, f.find('@')); std::ranges::find(names, n) == names.end()) names.push_back(n);
    if (names.empty()) return notify("No language server has run yet");
    find_choose_item("A language server's log", names, [this, names](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        const std::string path = Lsp::log_path(names[static_cast<size_t>(i)]);
        if (fs_kind(path) != 1) return notify("No log of " + names[static_cast<size_t>(i)] + " yet", 1);
        open_path(path.c_str(), true);
    });
}

// The files the servers could not read whole (fatal errors), and what
// their logs say went wrong (clangd's "E[...]" lines, an "error" a server
// logged), the last of them.
std::string App::index_failures_text() {
    std::string out = "Files the language servers could not read\n\n";
    size_t any = 0;
    for (const Lsp::ServerRow& r : lsp_->server_rows()) {
        const std::vector<std::pair<std::string, std::string>> bad = lsp_->fatal_files(r.shown);
        std::vector<std::string> said;
        std::string log;
        if (fs_read(Lsp::log_path(r.name), &log, 4u << 20)) {
            for (size_t at = 0; at < log.size();) {
                size_t nl = log.find('\n', at);
                if (nl == std::string::npos) nl = log.size();
                const std::string_view l(log.data() + at, nl - at);
                at = nl + 1;
                if (l.starts_with("E[") || l.starts_with("[error]") || l.find("Failed to compile") != std::string_view::npos ||
                    l.find("Failed to prepare") != std::string_view::npos)
                    said.emplace_back(l.substr(0, 300));
            }
            if (said.size() > 30) said.erase(said.begin(), said.end() - 30);
        }
        if (bad.empty() && said.empty()) continue;
        out += r.shown + " (" + r.root + ")\n";
        for (const auto& [path, why] : bad) out += "  " + path + "\n      " + why.substr(0, why.find('\n')) + "\n";
        if (!said.empty()) {
            out += "  its log's errors (the last " + std::to_string(said.size()) + "):\n";
            for (const std::string& l : said) out += "    " + l + "\n";
        }
        ++any;
    }
    if (!any) out += "None: every file the servers were given was read (as far as they say).\n";
    return out;
}

void App::index_failures_show() { text_tab("Files not read", index_failures_text()); }

// ---------------------------------------------------------------- the file manager

namespace {

// A program run, its output thrown away, waited for; its exit status (-1: not started).
int run_quiet(const std::vector<std::string>& argv) {
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    for (const int fd : {0, 1, 2}) posix_spawn_file_actions_addopen(&fa, fd, "/dev/null", fd == 0 ? O_RDONLY : O_WRONLY, 0);
    posix_spawnattr_t attr;
    spawn_attr_init(&attr);
    pid_t pid = 0;
    int st = -1;
    if (posix_spawnp(&pid, args[0], &fa, &attr, args.data(), environ) == 0) {
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
        st = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    }
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    return st;
}

#if !defined(__APPLE__)  // (a Mac's Finder is told the path itself)
std::string file_uri(const std::string& path) {
    std::string out = "file://";
    for (const unsigned char c : path) {
        if (std::isalnum(c) || std::strchr("/-_.~", c)) out += static_cast<char>(c);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            out += b;
        }
    }
    return out;
}
#endif

}  // namespace

// The file chosen in the system's file manager: macOS's Finder (open -R);
// elsewhere the file manager's own D-Bus call that shows a file in its
// folder (FileManager1.ShowItems), else its folder opened (xdg-open).
void App::reveal_in_file_manager(const std::string& path) {
    if (path.empty()) return notify("No file to show", 1);
    if (is_remote(path)) return notify("That is on another machine: the file manager here cannot show it", 1);
    const std::string full = full_path(path);
#if defined(__APPLE__)
    std::thread([full] { run_quiet({"open", "-R", full}); }).detach();
#else
    std::thread([full] {
        const std::string uri = "['" + file_uri(full) + "']";
        if (run_quiet({"gdbus", "call", "--session", "--dest", "org.freedesktop.FileManager1", "--object-path", "/org/freedesktop/FileManager1", "--method",
                       "org.freedesktop.FileManager1.ShowItems", uri, ""}) == 0)
            return;
        run_quiet({"xdg-open", fs_kind(full) == 2 ? full : parent_of(full)});
    }).detach();
#endif
}

// ---------------------------------------------------------------- layouts by name

namespace {

// Where a project's layouts are kept: blit's cache, by a hash of the folder.
std::string layouts_dir(const std::string& folder) {
    u64 h = 1469598103934665603ull;
    for (const char c : folder) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char name[32];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(h));
    return cache_dir() + "/layouts/" + name;
}

bool layout_name_ok(const std::string& name) {
    if (name.empty() || name.size() > 60 || name[0] == '.') return false;
    for (const char c : name)
        if (c == '/' || c == '\\' || c == '\n' || static_cast<unsigned char>(c) < 0x20) return false;
    return true;
}

}  // namespace

std::vector<std::string> App::layout_names() {
    std::vector<std::string> out;
    const std::string* root = panel_root();
    for (const FsEntry& e : fs_list(layouts_dir(root ? *root : std::string())))
        if (!e.dir && e.name.ends_with(".layout")) out.push_back(e.name.substr(0, e.name.size() - 7));
    return out;
}

bool App::layout_save(const std::string& name) {
    if (!layout_name_ok(name)) return notify("A layout's name is a word or a few, with no slash", 1), false;
    const std::string* root = panel_root();
    const std::string dir = layouts_dir(root ? *root : std::string());
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/" + name + ".layout", layout_text(), &err)) return notify("The layout could not be kept: " + err, kError), false;
    notify("Layout \"" + name + "\" kept");
    return true;
}

bool App::layout_restore(const std::string& name) {
    const std::string* root = panel_root();
    std::string text;
    if (!layout_name_ok(name) || !fs_read(layouts_dir(root ? *root : std::string()) + "/" + name + ".layout", &text)) return notify("No layout called \"" + name + "\"", 1), false;
    if (!layout_apply_text(text)) return notify("The layout \"" + name + "\" could not be read", 1), false;
    return true;
}

bool App::layout_delete(const std::string& name) {
    const std::string* root = panel_root();
    if (!layout_name_ok(name)) return false;
    return ::unlink((layouts_dir(root ? *root : std::string()) + "/" + name + ".layout").c_str()) == 0;
}

void App::layout_save_ask() {
    find_choose(kFindInput, "Keep the layout as", {}, [this](const std::string& name) {
        if (!name.empty()) layout_save(name);
    });
}

void App::layout_choose() {
    const std::vector<std::string> names = layout_names();
    if (names.empty()) return notify("No layouts kept for this folder yet (Keep the layout as\xE2\x80\xA6)");
    find_choose_item("Layout", names, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) layout_restore(names[static_cast<size_t>(i)]);
    });
}

void App::layout_delete_choose() {
    const std::vector<std::string> names = layout_names();
    if (names.empty()) return notify("No layouts kept for this folder");
    find_choose_item("Forget the layout", names, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size() && layout_delete(names[static_cast<size_t>(i)])) notify("Forgot the layout \"" + names[static_cast<size_t>(i)] + "\"");
    });
}

// A debug session begun: the layout called "debug" (one kept for the
// folder; else the side panel on its Debug tab), the one before kept; the
// session ended: that one back. layout.debug off: neither.
void App::layout_debug_follow() {
    if (!debugui_) return;
    const bool on = cfg_.layout_debug && debug_running();
    if (on == layout_debugging_) return;
    layout_debugging_ = on;
    if (on) {
        layout_before_debug_ = layout_text();
        const std::vector<std::string> names = layout_names();
        if (std::ranges::find(names, std::string("debug")) != names.end()) {
            layout_restore("debug");
        } else {
            bool open = false;
            std::string tab;
            int cols = 0;
            panel_session(&open, &tab, &cols);
            panel_session_set(true, "Debug", cols);
            place_panes(px_w_, px_h_);
        }
    } else if (!layout_before_debug_.empty()) {
        // (The layout before back, but the file and line the session
        // stopped at kept in front: ending the session is no jump away
        // from where it was looked at.)
        std::string path;
        u64 at = 0;
        if (pane_ && pane_ != dock_pane() && pane_->doc && !pane_->doc->ed.path.empty() && !debug_console_doc(*pane_->doc))
            path = pane_->doc->ed.path, at = pane_->doc->ed.cursor();
        layout_apply_text(std::exchange(layout_before_debug_, std::string()));
        if (!path.empty() && open_path(path.c_str()) && pane_->doc && !pane_->doc->loading) {
            pane_->doc->ed.move_to(std::min<u64>(at, pane_->doc->ed.buf.size()), false);
            scroll_to_cursor(true);
        }
    }
    dirty_ = true;
}

}  // namespace blit

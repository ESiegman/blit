// What blit says about itself: the keys that shadow one another (the
// keys' conflict report), what it is doing and how much memory it holds
// (the self-diagnostics view), and what it has asked of the network.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "app.hpp"
#include "applua.hpp"
#include "fsio.hpp"
#include "keymap.hpp"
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

}  // namespace blit

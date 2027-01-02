// Workspaces and their perspectives. A workspace is the folders worked in
// (the root, and those added beside it), the settings it makes of its own
// (over overrides.conf's, under the project's .blit/init.lua) and the
// perspective last put in place; a perspective is a layout by name (the
// splits and their files, the side panel, the dock). Both are kept in
// blit's state folder, never in the project (workspacefile.hpp says how):
// a named workspace in workspaces/NAME/, a root folder's own (the one it
// has until it is saved by a name) in workspaces/.folders/HASH/. The
// layouts kept by name before workspaces (blit's cache, layouts/HASH/)
// become the perspectives of the folder's own workspace the first time it
// is used. The root folder now worked in takes the workspace it was last
// worked in as (workspaces/last), else its own.
#include <unistd.h>

#include <algorithm>

#include "app.hpp"
#include "appcommands.hpp"
#include "appdebug.hpp"
#include "appdebugdata.hpp"
#include "appheapmap.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "overrides.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "workspacefile.hpp"
#include "treehost.hpp"

namespace blit {

namespace {

constexpr const char* kPerspective = ".perspective";

std::vector<std::string> names_in(const std::string& dir, std::string_view ending) {
    std::vector<std::string> out;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && e.name.ends_with(ending) && e.name.size() > ending.size()) out.push_back(e.name.substr(0, e.name.size() - ending.size()));
    std::ranges::sort(out);
    return out;
}

// A root folder's own workspace, the first time: the layouts it had by
// name (blit's cache) taken in as its perspectives. (They are left where
// they were, for a blit of before.)
void take_old_layouts(const std::string& dir, const std::string& root) {
    if (fs_kind(dir)) return;
    const std::string old = cache_dir() + "/layouts/" + folder_hash(root);
    const std::vector<std::string> names = names_in(old, ".layout");
    if (names.empty()) return;
    std::string err, text;
    if (!fs_mkdirs(dir, &err)) return;
    for (const std::string& n : names)
        if (fs_read(old + "/" + n + ".layout", &text)) (void)fs_write(dir + "/" + n + kPerspective, text, &err);
}

std::string base_name(const std::string& path) { return std::string(path_base(path)); }

}  // namespace

std::string App::workspaces_dir() const { return blit_state_dir() + "/workspaces"; }

std::string App::workspace_dir_of(const std::string& name, const std::string& root) const {
    if (!name.empty()) return workspaces_dir() + "/" + name;
    const std::string dir = workspaces_dir() + "/.folders/" + folder_hash(root);
    take_old_layouts(dir, root);
    return dir;
}

std::string App::workspace_dir() const { return workspace_dir_of(workspace_name_, workspace_root_); }

std::string App::workspace_shown() const {
    if (!workspace_name_.empty()) return workspace_name_;
    return workspace_root_.empty() ? std::string("no folder") : base_name(workspace_root_);
}

bool App::workspace_read(WorkspaceFile* w) const {
    std::string text, why;
    *w = WorkspaceFile{};
    return fs_read(workspace_dir() + "/workspace", &text) && workspace_parse(text, w, &why);
}

bool App::workspace_write(const WorkspaceFile& w) {
    const std::string dir = workspace_dir();
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/workspace", workspace_format(w), &err)) return notify("The workspace could not be kept: " + err, kError), false;
    return true;
}

// Its settings as a layer of their own (App::all_settings), said to be
// the workspace's; put into effect if they changed.
void App::workspace_apply_settings(const WorkspaceFile& w) {
    std::vector<ConfigSetting> next;
    for (const WorkspaceFile::Setting& s : w.settings) next.push_back({s.key, config_literal(s.value), "workspace " + workspace_shown()});
    auto same = [&] {
        if (next.size() != workspace_settings_.size()) return false;
        for (size_t i = 0; i < next.size(); ++i)
            if (next[i].key != workspace_settings_[i].key || next[i].value != workspace_settings_[i].value || next[i].from != workspace_settings_[i].from) return false;
        return true;
    };
    if (same()) return;
    workspace_settings_ = std::move(next);
    apply_config(make_config(all_settings()));
    settings_relay();
}

void App::workspace_follow(const std::string& root) {
    if (opt_.clean) return;
    std::string last;
    fs_read(workspaces_dir() + "/last", &last);
    std::string name = workspace_last_of(last, root);
    if (!name.empty() && (!workspace_name_ok(name) || fs_kind(workspaces_dir() + "/" + name + "/workspace") != 1)) name.clear();
    workspace_name_ = name;
    workspace_root_ = root;
    WorkspaceFile w;
    workspace_read(&w);
    perspective_ = w.perspective;
    workspace_apply_settings(w);
}

std::vector<std::string> App::workspace_names() {
    std::vector<std::string> out;
    for (const FsEntry& e : fs_list(workspaces_dir()))
        if (e.dir && workspace_name_ok(e.name) && fs_kind(workspaces_dir() + "/" + e.name + "/workspace") == 1) out.push_back(e.name);
    std::ranges::sort(out);
    return out;
}

// The workspace as it is now, under a name: its folders, its settings, its
// perspectives (copied, where the new one has none of that name), and
// the root folder from now on worked in as it.
bool App::workspace_save(const std::string& name) {
    if (!workspace_name_ok(name)) return find_ask_again()("A workspace's name is a word or a few, with no slash"), false;
    if (workspace_root_.empty()) return notify("Open a folder first: a workspace is the folders worked in", 1), false;
    WorkspaceFile w;
    workspace_read(&w);
    w.folders = {workspace_root_};
    for (const std::string& f : panel_extras()) w.folders.push_back(f);
    w.perspective = perspective_;
    const std::string from = workspace_dir(), to = workspace_dir_of(name, workspace_root_);
    std::string err, text;
    if (!fs_mkdirs(to, &err)) return notify("The workspace could not be kept: " + err, kError), false;
    if (from != to)
        for (const std::string& p : names_in(from, kPerspective))
            if (!fs_kind(to + "/" + p + kPerspective) && fs_read(from + "/" + p + kPerspective, &text)) (void)fs_write(to + "/" + p + kPerspective, text, &err);
    std::string last;
    fs_read(workspaces_dir() + "/last", &last);
    if (!fs_write(workspaces_dir() + "/last", workspace_last_set(last, workspace_root_, name), &err)) return notify("The workspace could not be kept: " + err, kError), false;
    workspace_name_ = name;
    if (!workspace_write(w)) return false;
    workspace_apply_settings(w);
    notify("Workspace \"" + name + "\" kept");
    return true;
}

// Its root folder opened (its session with it), worked in as this
// workspace, the folders beside it added, its last perspective put in place.
bool App::workspace_open(const std::string& name) {
    std::string text, why, err;
    WorkspaceFile w;
    if (!workspace_name_ok(name) || !fs_read(workspaces_dir() + "/" + name + "/workspace", &text) || !workspace_parse(text, &w, &why) || w.folders.empty())
        return notify("No workspace called \"" + name + "\"", 1), false;
    if (fs_kind(w.folders[0]) != 2) return notify("The workspace \"" + name + "\"'s folder is not there: " + w.folders[0], 1), false;
    std::string last;
    fs_read(workspaces_dir() + "/last", &last);
    (void)fs_write(workspaces_dir() + "/last", workspace_last_set(last, w.folders[0], name), &err);
    project_open(w.folders[0]);  // (which takes the workspace: workspace_follow)
    if (workspace_name_ != name) workspace_follow(w.folders[0]);
    std::vector<std::string> extras;
    for (size_t i = 1; i < w.folders.size(); ++i)
        if (tree_address(w.folders[i]) || fs_kind(w.folders[i]) == 2) extras.push_back(w.folders[i]);
    panel_extras_set(extras);
    if (const std::vector<std::string> kept = perspective_names(); !w.perspective.empty() && std::ranges::find(kept, w.perspective) != kept.end()) perspective_restore(w.perspective, false);
    dirty_ = true;
    return true;
}

bool App::workspace_delete(const std::string& name) {
    if (!workspace_name_ok(name)) return false;
    const std::string dir = workspaces_dir() + "/" + name;
    if (fs_kind(dir + "/workspace") != 1) return false;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir) ::unlink((dir + "/" + e.name).c_str());
    if (::rmdir(dir.c_str()) != 0) return false;
    // (Each folder that was worked in as it: its own workspace again.)
    std::string last, out;
    fs_read(workspaces_dir() + "/last", &last);
    for (size_t at = 0; at < last.size();) {
        size_t nl = last.find('\n', at);
        if (nl == std::string::npos) nl = last.size();
        const std::string line = last.substr(at, nl - at);
        at = nl + 1;
        if (!line.ends_with("\t" + name)) out += line + "\n";
    }
    std::string err;
    (void)fs_write(workspaces_dir() + "/last", out, &err);
    if (workspace_name_ == name) workspace_follow(workspace_root_);
    return true;
}

// One of its own settings (v null: taken out), checked as init.lua's would
// be, kept in its file and put into effect.
std::string App::workspace_set(const std::string& key, const ConfigValue* v) {
    if (key == "trust.projects") return "trust.projects is yours to set (init.lua), not a workspace's";
    if (v) {
        Config probe = cfg_;
        if (std::string wrong = config_set(probe, {key, config_literal(*v), "workspace"}); !wrong.empty()) {
            while (wrong.ends_with('\n')) wrong.pop_back();
            return wrong;
        }
    }
    WorkspaceFile w;
    if (!workspace_read(&w) && !workspace_root_.empty()) {
        w.folders = {workspace_root_};
        for (const std::string& f : panel_extras()) w.folders.push_back(f);
    }
    workspace_setting(&w, key, v);
    if (!workspace_write(w)) return "the workspace could not be kept";
    workspace_apply_settings(w);
    return {};
}

void App::workspace_save_ask() {
    find_choose(kFindInput, "Save the workspace as", workspace_name_, [this](const std::string& name) {
        if (name.empty()) return;
        // (Another workspace of that name is asked about first; the one worked in is only kept again.)
        FileWrite w(workspaces_dir() + "/" + name + "/workspace", "the workspace \"" + name + "\" written over");
        w.called = "The workspace \"" + name + "\"";
        if (std::string why; name != workspace_name_ && std::ranges::contains(workspace_names(), name) && !write_ask(w, &why)) return why.empty() ? void() : notify("Not saved: " + why, 1);
        (void)write_over(std::move(w), [&] { return workspace_save(name); });
    });
}

void App::workspace_choose() {
    const std::vector<std::string> names = workspace_names();
    if (names.empty()) return notify("No workspaces saved yet (Save workspace as\xE2\x80\xA6)");
    find_choose_item("Open the workspace", names, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) workspace_open(names[static_cast<size_t>(i)]);
    });
}

void App::workspace_delete_choose() {
    const std::vector<std::string> names = workspace_names();
    if (names.empty()) return notify("No workspaces saved");
    find_choose_items("Delete the workspace", names, [this, names](const std::vector<int>& some) {
        std::vector<std::string> chosen, gone;
        for (const int i : some)
            if (static_cast<size_t>(i) < names.size()) chosen.push_back("\"" + names[static_cast<size_t>(i)] + "\"");
        if (chosen.empty()) return;
        const bool one = chosen.size() == 1;
        if (!confirm("Delete the " + std::string(one ? "workspace " : "workspaces ") + files_said(chosen) + (one ? ", its settings and its perspectives? Its" : ", their settings and their perspectives? Their") + " folders are not touched.", "Delete", "Cancel", false)) return;
        for (const int i : some)
            if (static_cast<size_t>(i) < names.size() && workspace_delete(names[static_cast<size_t>(i)])) gone.push_back("\"" + names[static_cast<size_t>(i)] + "\"");
        if (!gone.empty()) notify("Deleted the " + std::string(gone.size() == 1 ? "workspace " : "workspaces ") + files_said(gone));
    });
}

// A setting for this workspace alone: chosen from every setting, then
// its value typed (as Lua writes it), or picked where it is one of a few words.
void App::workspace_set_ask() {
    std::vector<std::string> keys;
    for (const char* k : config_keys()) keys.emplace_back(k);
    find_choose_item("Set for the workspace " + workspace_shown(), keys, [this, keys](int i) {
        if (i < 0 || static_cast<size_t>(i) >= keys.size()) return;
        const std::string key = keys[static_cast<size_t>(i)];
        const auto set = [this, key](const ConfigValue& v) {
            if (const std::string wrong = workspace_set(key, &v); !wrong.empty()) return notify(wrong, kError);
            notify(key + " set for the workspace " + workspace_shown());
        };
        if (setting_pick(key, set)) return;
        find_choose(kFindInput, key + " (as Lua writes it: true, 14, \"Menlo\")", lua_literal(config_get(cfg_, key)), [key, set](const std::string& typed) -> std::string {
            ConfigValue v;
            std::string why;
            if (!lua_literal_parse(typed, &v, &why)) return key + ": " + why;
            set(v);
            return {};
        }, false, AskKeep::kNever);
    });
}

void App::workspace_unset_choose() {
    WorkspaceFile w;
    workspace_read(&w);
    std::vector<std::string> keys;
    for (const WorkspaceFile::Setting& s : w.settings) keys.push_back(s.key + " = " + lua_literal(s.value));
    if (keys.empty()) return notify("The workspace " + workspace_shown() + " sets nothing of its own");
    find_choose_items("Remove the workspace's setting", keys, [this, w](const std::vector<int>& some) {
        std::vector<std::string> gone;
        for (const int i : some) {
            if (static_cast<size_t>(i) >= w.settings.size()) continue;
            const std::string key = w.settings[static_cast<size_t>(i)].key;
            if (const std::string wrong = workspace_set(key, nullptr); !wrong.empty()) return notify(wrong, kError);
            gone.push_back(key);
        }
        if (!gone.empty()) notify(files_said(gone) + (gone.size() == 1 ? " is" : " are") + " no longer set by the workspace " + workspace_shown());
    });
}

// ---------------------------------------------------------------- perspectives

std::vector<std::string> App::perspective_names() { return names_in(workspace_dir(), kPerspective); }

bool App::perspective_save(const std::string& name) {
    if (!workspace_name_ok(name)) return find_ask_again()("A perspective's name is a word or a few, with no slash"), false;
    const std::string dir = workspace_dir();
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/" + name + kPerspective, layout_text(), &err)) return notify("The perspective could not be kept: " + err, kError), false;
    perspective_ = name;
    if (WorkspaceFile w; workspace_read(&w)) {  // (the workspace's last perspective, when it has a file)
        w.perspective = name;
        workspace_write(w);
    }
    notify("Perspective \"" + name + "\" kept");
    return true;
}

bool App::perspective_restore(const std::string& name, bool remember) {
    std::string text;
    if (!workspace_name_ok(name) || !fs_read(workspace_dir() + "/" + name + kPerspective, &text)) return notify("No perspective called \"" + name + "\"", 1), false;
    if (!layout_apply_text(text)) return notify("The perspective \"" + name + "\" could not be read", 1), false;
    if (remember) {
        perspective_ = name;
        if (WorkspaceFile w; workspace_read(&w) && w.perspective != name) {
            w.perspective = name;
            workspace_write(w);
        }
    }
    return true;
}

bool App::perspective_delete(const std::string& name) {
    if (!workspace_name_ok(name)) return false;
    if (::unlink((workspace_dir() + "/" + name + kPerspective).c_str()) != 0) return false;
    if (perspective_ == name) perspective_.clear();
    return true;
}

void App::perspective_save_ask() {
    find_choose(kFindInput, "Save the perspective as", perspective_, [this](const std::string& name) {
        if (name.empty()) return;
        FileWrite w(workspace_dir() + "/" + name + kPerspective, "the perspective \"" + name + "\" written over");
        w.called = "The perspective \"" + name + "\"";
        if (std::string why; name != perspective_ && std::ranges::contains(perspective_names(), name) && !write_ask(w, &why)) return why.empty() ? void() : notify("Not saved: " + why, 1);
        (void)write_over(std::move(w), [&] { return perspective_save(name); });
    });
}

void App::perspective_choose() {
    const std::vector<std::string> names = perspective_names();
    if (names.empty()) return notify("No perspectives kept in this workspace yet (Save perspective as\xE2\x80\xA6)");
    find_choose_item("Perspective", names, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) perspective_restore(names[static_cast<size_t>(i)]);
    });
}

void App::perspective_delete_choose() {
    const std::vector<std::string> names = perspective_names();
    if (names.empty()) return notify("No perspectives kept in this workspace");
    find_choose_items("Delete the perspective", names, [this, names](const std::vector<int>& some) {
        std::vector<std::string> gone;
        for (const int i : some)
            if (static_cast<size_t>(i) < names.size() && perspective_delete(names[static_cast<size_t>(i)])) gone.push_back("\"" + names[static_cast<size_t>(i)] + "\"");
        if (!gone.empty()) notify("Deleted the " + std::string(gone.size() == 1 ? "perspective " : "perspectives ") + files_said(gone));
    });
}

// A debug session begun: the perspective called "debug" (one kept in the
// workspace; else the side panel on its Debug tab), the layout before kept;
// the session ended: that one back. layout.debug off: neither.
void App::layout_debug_follow() {
    if (!debug().made()) return;
    const bool on = cfg_.layout_debug && dbg().debug_running();
    if (on == layout_debugging_) return;
    layout_debugging_ = on;
    const OpenScope why(*this, OpenBy::kDebug, on ? "a debug session began, and its layout was put up" : "the debug session ended, and the layout before it came back", "blit.opt.layout.debug = false");
    if (on) {
        layout_before_debug_ = layout_text();
        const std::vector<std::string> names = perspective_names();
        if (std::ranges::find(names, std::string("debug")) != names.end()) {
            perspective_restore("debug", false);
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
        if (pane_ && pane_ != dock_pane() && pane_->doc && !pane_->doc->ed.path.empty() && !debug().console_doc(*pane_->doc))
            path = pane_->doc->ed.path, at = pane_->doc->ed.cursor();
        // (And what the run left to be read stays on show: a plot of its log
        // points, the order of its locks, the board's heap.)
        std::vector<u64> read = debug_data().on_show();
        if (const u64 heap = heap_map().board_tab_on_show()) read.push_back(heap);
        const u64 docked = dock_pane() && dock_pane()->doc ? dock_pane()->doc->id : 0;
        layout_apply_text(std::exchange(layout_before_debug_, std::string()));
        if (!path.empty() && open_path(path.c_str()) && pane_->doc && !pane_->doc->loading) {
            pane_->doc->ed.move_to(std::min<u64>(at, pane_->doc->ed.buf.size()), false);
            scroll_to_cursor(true);
        }
        for (const u64 id : read)
            if (id != docked) tab_beside(id, false);
        if (std::ranges::find(read, docked) != read.end()) tab_beside(docked, true);
    }
    dirty_ = true;
}

BLIT_COMMANDS(Workspaces, 1810) {
    cmds.own("Save perspective as\xE2\x80\xA6", {}, [this] { perspective_save_ask(); });
    cmds.own("Switch perspective\xE2\x80\xA6", {}, [this] { perspective_choose(); });
    cmds.own("Delete perspective\xE2\x80\xA6", {}, [this] { perspective_delete_choose(); });
    cmds.renamed("Keep the layout as\xE2\x80\xA6", "Save perspective as\xE2\x80\xA6");
    cmds.renamed("Switch to a layout\xE2\x80\xA6", "Switch perspective\xE2\x80\xA6");
    cmds.renamed("Forget a layout\xE2\x80\xA6", "Delete perspective\xE2\x80\xA6");
    cmds.own("Save workspace as\xE2\x80\xA6", {}, [this] { workspace_save_ask(); });
    cmds.own("Open workspace\xE2\x80\xA6", {}, [this] { workspace_choose(); });
    cmds.own("Delete workspace\xE2\x80\xA6", {}, [this] { workspace_delete_choose(); });
    cmds.own("Set a setting for this workspace\xE2\x80\xA6", {}, [this] { workspace_set_ask(); });
    cmds.own("Remove a setting of this workspace\xE2\x80\xA6", {}, [this] { workspace_unset_choose(); });
}

}  // namespace blit

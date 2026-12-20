#pragma once
// ScriptAccess: init.lua and the plugins: their events, hooks and functions,
// what they add to the window (buttons, status items, panels, menu keys, the
// tree's decorations, a right-click menu's items), their completions and
// hover.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "common.hpp"

namespace blit {

struct ScriptUi;

// A field of a User event's data for init.lua's handlers (script_event):
// a string, a whole number, a number or true or false (kind 's', 'n', 'f',
// 'b').
struct ScriptField {
    std::string key, text;
    double num = 0;
    char kind = 's';
};

// A key of the command menu's from a plugin (blit.menu.add): the keys
// after the menu's own, its words, and what it does (a command by name,
// Vim's keys, a group, or a Lua function of the plugin's).
struct ScriptMenuKey {
    std::string keys, label, command, vim;
    bool group = false, fn = false;
};

// What the plugins add to the window (appplugins.hpp): a toolbar button
// (blit.toolbar), a status item (blit.status), an icon a panel's row draws
// over its cells (two columns), what a plugin shows beside a file in the
// tree (blit.tree.decorate), a right-click menu's item (no label: a rule
// between the ones on either side) and what a plugin's item is told of
// where the menu was opened (a buffer, a line, a path).
struct ScriptButton {
    std::string icon, text, tip;
    u32 ink = 0;
    bool lit = false, enabled = true;
};
struct ScriptStatus {
    std::string id, text;
    u32 ink = 0, style = 0;
    bool left = false;
    int priority = 4;
    bool clickable = false;
};
struct ScriptIcon {
    u32 row, col;
    int icon;  // (UiIcon)
    u32 ink;
};
struct ScriptTreeDeco {
    std::string text, owner;
    u32 ink = 0, name_ink = 0;
    bool name = false;  // whether name_ink is the name's
};
struct ContextItem {
    std::string label, keys;
    std::function<void()> run;
};
using ContextField = std::pair<std::string, std::variant<std::string, i64, bool>>;

class ScriptAccess {
public:
    virtual ~ScriptAccess() = default;

    // A program run as a script's are (its network use logged), what it said
    // given to `done` on the main thread.
    virtual void script_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) = 0;

    // A User event of a feature's own for init.lua's handlers (blit.on("User",
    // { pattern = ... })), its data given them.
    virtual void script_event(const std::string& pattern, const std::string& file, std::vector<ScriptField> data) = 0;

    // The memory init.lua's and the plugins' Lua holds (false: none runs).
    virtual bool lua_memory(u64* bytes) = 0;

    // The plugins' menu keys, how many times they have changed, one's function
    // run.
    virtual std::vector<ScriptMenuKey> script_menu_keys() = 0;
    virtual u64 script_menu_gen() = 0;
    virtual void script_menu_run(const std::string& keys) = 0;

    // For what plugins add to the window (appplugins.hpp): the scripts'
    // state (App's: the Lua engine and the API fill it; null until there
    // is a script).
    virtual ScriptUi* script_ui() = 0;

    // The Lua engine's (applua.cpp): a function on the stack called (in
    // script.timeout_ms, or budget_ms); blit[table][name] put on the stack;
    // a Lua state made if there is none; a folder's .lua files run; an
    // event's handlers told (the event as scripthooks.hpp numbers it), at
    // once (fire) or when no script runs; which events are listened for,
    // looked at again; a function's call counted (true: it failed often
    // enough to be turned off); whether every key is looked at (a mapping
    // is set); blit.ui.status's text taken down; the settings a plugin set
    // forgotten (and what is left put into effect); the box's picker of a
    // script's shut.
    virtual bool script_call(int nargs, int nres, const char* what, float budget_ms = 0) = 0;
    virtual bool script_lib(const char* table, const char* name) = 0;
    virtual bool script_ensure() = 0;
    virtual void script_run_dir(const std::string& dir) = 0;
    virtual void script_hook(u32 event, u64 doc, const std::string& file, const std::string& match) = 0;
    virtual void script_fire_hook(u32 event, u64 doc, const std::string& file, const std::string& match) = 0;
    virtual void script_mask() = 0;
    virtual bool script_strike(bool ok, u32& fails, const std::string& owner, const std::string& what) = 0;
    virtual void script_keys_set(bool on) = 0;
    virtual void script_status_clear() = 0;
    virtual void script_settings_forget(const std::vector<std::string>& keys) = 0;
    virtual void find_drop_script() = 0;

    // A plugin's panel in the side panel (its id: "" when none is on show),
    // opened there and shut (to Files; hide: the panel shuts too), and whether
    // it is on show; the right strip's tool window of a plugin's (the one it
    // last showed, and the one on show now: "" none), shown, shut (and
    // forgotten).
    virtual std::string panel_script_id() = 0;
    virtual void panel_open_script(const std::string& id, bool focus) = 0;
    virtual void panel_close_script(const std::string& id, bool hide) = 0;
    virtual bool panel_script_showing(const std::string& id) = 0;
    virtual std::string right_script_id() = 0;
    virtual std::string right_script_shown() = 0;
    virtual void right_show_script(const std::string& id) = 0;
    virtual void right_script_close() = 0;

    // The plugins' part's, for the frame's buttons (appplugins.hpp).
    virtual std::vector<ScriptButton> script_buttons() = 0;
    virtual u32 script_panel_count(bool right) = 0;
    virtual std::string script_panel_id(bool right, u32 i) = 0;
    virtual std::string script_panel_title(const std::string& id) = 0;
    virtual std::string script_panel_icon(const std::string& id) = 0;
    virtual std::string script_panel_badge(const std::string& id, u32* ink) = 0;
    virtual u32 script_panel_actions(const std::string& id, std::vector<std::pair<std::string, std::string>>* out) = 0;
    virtual bool script_panel_shown(const std::string& id) = 0;
    virtual bool script_panel_show(const std::string& id, bool focus) = 0;
    virtual bool script_panel_hide(const std::string& id) = 0;
    virtual void script_panel_act(const std::string& id, int action) = 0;
    virtual void script_toolbar_click(u32 i) = 0;

    // init.lua's path.
    virtual std::string init_path() = 0;

    // A change of mode noted for the scripts (where a handler wants it); the
    // keys of a mapping under way, and a script's text for the bottom line.
    virtual void script_mode_note() = 0;
    virtual std::string script_pending_keys() = 0;
    virtual std::string script_status() = 0;
};

}  // namespace blit

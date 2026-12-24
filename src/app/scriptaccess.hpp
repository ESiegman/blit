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
#include "scriptitems.hpp"

struct lua_State;

namespace blit {

struct DebugValue;
struct ScriptUi;
struct ScriptAnswer;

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
    virtual bool script_call_text(const char* table, const char* name, const std::string& text) = 0;  // blit[table][name](text), if there is one
    virtual bool script_ensure() = 0;
    virtual void script_run_dir(const std::string& dir) = 0;
    virtual void script_tasks_cancel(const std::string& owner) = 0;  // a plugin's tasks (blit.async)
    virtual void script_hook(u32 event, u64 doc, const std::string& file, const std::string& match) = 0;
    virtual void script_fire_hook(u32 event, u64 doc, const std::string& file, const std::string& match) = 0;
    virtual void script_mask() = 0;

    // A function of a script's (its reference) called with what `push` leaves
    // on the stack, as a task that takes a slice of the frame at a time and
    // may wait (blit.async): `done` is told what came of it, once, perhaps
    // before this returns, while Lua runs (it reads the answer and keeps it:
    // nothing else). *run: its number, set before it begins (0: it did not).
    // Called off: told so. Only while no script runs (script_idle).
    virtual bool script_idle() = 0;
    virtual void script_ask(int fn, const std::function<void(lua_State*)>& push, u64* run, std::function<void(const ScriptAnswer&)> done) = 0;
    virtual void script_ask_stop(u64 run) = 0;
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

    // A script's view of a debugged value (fn: the function blit.debug.view
    // was given for `type`) called with the value as a table, and what it
    // gave read: false if the call failed (and the error was said).
    virtual bool script_debug_view(int fn, const std::string& type, const DebugValue& v, ScriptDebugView* out) = 0;

    // For the scripts' debugger (appscriptdebug.hpp). Whether the script
    // running now can wait where it is (if not, why), and the window run from
    // inside its call until it is let go; every state's hook set again; a
    // protected call of the debugger's own, given script.timeout_ms; init.lua
    // and the plugins run again once no script runs; the file a chunk is from,
    // by its name in Lua ("@init.lua"; "": none).
    virtual bool script_can_hold(std::string* why) = 0;
    virtual void script_hold() = 0;
    virtual void script_let_go() = 0;
    virtual void script_hooks() = 0;
    virtual int script_pcall(lua_State* L, int nargs, int nres) = 0;
    virtual void script_again() = 0;
    virtual std::string script_file_named(const std::string& chunk) = 0;
    // A snippet of a script's, by its number (ScriptUi::OwnSnippet::id): its
    // body as its function gives it (stop -1), or what goes in at a stop, a
    // snippet's body too. False when it has no such function, or it gave
    // nothing (or failed, and the error was said).
    virtual bool script_snippet(u64 id, i64 stop, const ScriptSnippetAsk& ask, std::string* body) = 0;

    // init.lua's path.
    virtual std::string init_path() = 0;

    // A change of mode noted for the scripts (where a handler wants it); the
    // keys of a mapping under way, and a script's text for the bottom line.
    virtual void script_mode_note() = 0;
    virtual std::string script_pending_keys() = 0;
    virtual std::string script_status() = 0;
};

}  // namespace blit

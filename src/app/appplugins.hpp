#pragma once
// What plugins add to the window, and plugins taken out and run again while
// blit runs (appplugin.cpp): loading a plugin's folder, its teardown, reload
// and unload (:PlugReload, :PlugUnload, :PlugLoad); its panels (a tab of the
// side panel, or a tool window of the right strip), toolbar buttons, status
// items and keys of the command menu; its completion and hover sources, its
// documents, what it shows beside files in the tree; and the right-click menus
// (one at a time, over everything), the editor's with the plugins' items. A
// feature of its own, through the parts of AppCore it takes. (The scripts'
// state, ScriptUi, stays App's: the Lua engine, applua.cpp, and the API
// scripts call, luaapi.cpp, fill it; it is lent here as
// ScriptAccess::script_ui.)
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "testaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;
struct TextBox;
struct ScriptUi;
class PanelPlots;

class PluginsFeature {
public:
    PluginsFeature(BufferAccess& docs, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, LspAccess& code,
                   ScriptAccess& scripts, TestAccess& tests, FrameAccess& frame, LayoutAccess& layout, InputAccess& input);
    ~PluginsFeature();
    PluginsFeature(const PluginsFeature&) = delete;
    PluginsFeature& operator=(const PluginsFeature&) = delete;

    // Loading: a plugin's folder (its lua/ to require from, its plugin/*.lua
    // run); the loaded plugin a file is in ("" none). Taken out and run
    // again alone, everything they made going with them.
    bool plugin_load_dir(const std::string& name, const std::string& dir, bool by_path);
    std::string plugin_of_path(const std::string& path) const;
    void plugin_teardown(const std::string& owner);
    bool plugin_reload(std::string name, bool announce = true);  // now, or once no script runs
    bool plugin_unload(const std::string& name);
    void plugin_stop(const std::string& name);
    void plugin_pending();     // the reloads asked for while a script ran
    bool plugin_check_disk();  // plugins whose files changed on disk: run again
    void plugin_commands();    // :PlugReload, :PlugUnload, :PlugLoad
    bool plugin_load_named(const std::string& what, const std::string& as, std::string* err);  // by its name in plugins/, or its folder
    void plugin_choose(int what);  // a picker of the plugins: 0 reload, 1 unload

    // A plugin's panels, toolbar buttons, status items and menu keys.
    u64 script_panels_gen() const;
    u32 script_panel_count(bool right) const;              // the panels on that side
    std::string script_panel_id(bool right, u32 i) const;  // the i-th of them
    std::string script_panel_title(const std::string& id) const;
    std::string script_panel_icon(const std::string& id) const;
    std::string script_panel_badge(const std::string& id, u32* ink) const;
    u32 script_panel_actions(const std::string& id, std::vector<std::pair<std::string, std::string>>* out) const;  // (icon, tip) each
    bool script_panel_shown(const std::string& id) const;
    bool script_panel_show(const std::string& id, bool focus);
    bool script_panel_hide(const std::string& id);
    void script_panels_seen();  // PanelShow and PanelHide for the panels whose showing changed
    void script_panel_render(const std::string& id, bool force);  // render() called, if it has one and is due
    void script_panel_call(const std::string& id, int which, u32 row);  // 0 open, 1 select, 2 menu
    void script_panel_act(const std::string& id, int action);  // a header button
    // Its cells; with `icons` (the studio frame's), the rows' icons to draw over them, two columns each.
    void script_panel_draw(const std::string& id, TextBox& box, bool focused, std::vector<ScriptIcon>* icons = nullptr);
    // The plots in its rows (blit.panel's `plot`): the side panel's, over its
    // cells; one row's, for the right strip. One made (Wake::kPanelPlots);
    // whether one is still to be.
    void script_panel_pictures(const std::string& id, FrameDesc& fd, int x, int y, int cw, int ch, const int* clip);
    bool script_panel_plot(const std::string& id, u32 row, FrameDesc& fd, int x, int y, int w, int h, const int* clip, std::string* said);
    void script_plots_done();
    bool script_plots_busy() const;
    bool script_panel_key(const std::string& id, const SDL_KeyboardEvent& k);
    bool script_panel_text(const std::string& id, std::string_view text);
    void script_panel_click(const std::string& id, int row, int col, const SDL_MouseButtonEvent& b);
    void script_panel_pick(const std::string& id, u32 row, int how);  // a row clicked: 0 chosen, 1 opened, 2 its menu
    void script_toolbar_click(u32 i);
    void script_status_click(const std::string& id);
    std::vector<ScriptButton> script_buttons() const;
    std::vector<ScriptStatus> script_status_items() const;
    u64 script_status_gen() const;
    std::vector<ScriptMenuKey> script_menu_keys() const;
    u64 script_menu_gen() const;
    void script_menu_run(const std::string& keys);
    void script_theme_seen();  // ColorScheme, when the theme in use is another
    std::string script_panel_dump(const std::string& id);  // (tests)
    std::string script_ui_dump();  // (tests) the panels, toolbar, status items and menu keys

    // The completion and hover sources: whether any is for the file in
    // front, and asked (`anchor`: the word's start).
    bool script_sources(bool hover) const;
    void script_complete_ask(u64 anchor);
    void script_hover_ask(u64 off, u64 w0, u64 w1, bool mouse);

    // A plugin's document (blit.doc.new): in a tab of the split in front
    // ("tab"), a split to the right or below ("right", "below"), or the dock
    // along the bottom with the terminals ("bottom"). Its id, 0 if not made.
    u64 script_doc_open(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus);
    bool script_doc_show(u64 id, bool focus);
    const ScriptTreeDeco* script_tree_deco(const std::string& path) const;
    u64 script_tree_gen() const;

    // Right-click menus: one at a time, over everything.
    void context_open(std::string where, int x, int y, std::vector<ContextItem> items);  // x, y: the window's pixels
    void context_close(std::string_view where = {});  // (only if it is that one's: "" any)
    bool context_is(std::string_view where) const;
    bool context_key(const SDL_KeyboardEvent& k);
    int context_row(int wy) const;
    bool context_mouse_down(const SDL_MouseButtonEvent& b);
    bool context_mouse_motion(const SDL_MouseMotionEvent& m);
    void context_layout(int w, int h, FrameDesc& fd);
    std::string context_dump(bool keys = false) const;  // (tests) "menu WHERE: item | >chosen", or "no menu"; with `keys`, "item (its keys)"
    bool context_pick(std::string_view label);  // (tests) the item with that label run, as a click would
    void editor_context(float mx, float my);  // the editor's: at the mouse (as SDL gives it)
    // The plugins' items for a menu (blit.menu.context), those whose `when` says so.
    std::vector<ContextItem> script_context(std::string_view where, std::vector<ContextField> ctx);
    // The text of a key the menu took (not to be typed): taken, and false again.
    bool context_text_take() { return std::exchange(context_text_, false); }
    void context_text_clear() { context_text_ = false; }

private:
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    LspAccess& code_;
    ScriptAccess& scripts_;
    TestAccess& tests_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    ScriptUi* script_ui() const { return scripts_.script_ui(); }
    bool script_source_call(bool hover, int nargs, int nres, const char* what, const std::string& id);  // a completion or hover source's

    void script_plots_sweep();
    std::unique_ptr<PanelPlots> plots_;
    struct ContextMenu;
    std::shared_ptr<ContextMenu> context_;
    bool context_text_ = false;  // (the text of a key the menu took: not typed)
};

}  // namespace blit

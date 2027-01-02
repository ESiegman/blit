// What plugins add to the window, and plugins taken out and run again
// while blit runs.
//
// - Ownership: everything a script registers (applua.hpp's ScriptUi) is
//   kept with the plugin whose file the registering code is in. A plugin
//   can be taken out alone (plugin_teardown) and its files run again
//   (plugin_reload): its mappings, commands, handlers, timers, programs,
//   boxes, marks, panels, toolbar buttons, status items, menu keys, build
//   and test hooks and settings go first, and its modules are required
//   afresh. A plugin's file saved in blit, or changed on disk while blit
//   was in the background, does this for that plugin; :PlugReload does it
//   by name, and blit.plugin.reload() from Lua.
// - Panels (blit.panel): a plugin's view, a tab of the side panel or a tool
//   window of the right strip, each with a button on the studio frame's
//   strips. What it shows is rows; the keys, the clicks and its menu call
//   the plugin's functions with the row. The side panel draws them in its
//   cells (apppanel.cpp), the right strip in the UI face (appright.cpp).
// - Toolbar buttons (blit.toolbar, appstudio.cpp), status items
//   (blit.status, appstatus.cpp) and keys of the command menu (blit.menu,
//   appleader.cpp) are kept here, and called from there.
#include <climits>
#include <cstdlib>

#include "actionrank.hpp"
#include "appplugins.hpp"
#include "docsaccess.hpp"
#include "fsio.hpp"
#include "luabuffer.hpp"
#include "luavalues.hpp"
#include "panelplots.hpp"
#include "apptest.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "git.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "paintnote.hpp"
#include "paths.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"
#include "vim.hpp"
#include "vivadomsgs.hpp"

namespace blit {

// A built-in icon by its name ("server", "chart"), for a plugin's button: -1 if it is none.
int ui_icon_named(std::string_view name) {
    static constexpr std::pair<std::string_view, UiIcon> kNames[] = {
        {"folder", UiIcon::kFolder},   {"folder-open", UiIcon::kFolderOpen}, {"file", UiIcon::kFile},       {"branch", UiIcon::kBranch},
        {"warning", UiIcon::kWarning}, {"error", UiIcon::kError},            {"hammer", UiIcon::kHammer},   {"play", UiIcon::kPlay},
        {"bug", UiIcon::kBug},         {"bolt", UiIcon::kBolt},              {"stop", UiIcon::kStop},       {"terminal", UiIcon::kTerminal},
        {"plug", UiIcon::kPlug},       {"flask", UiIcon::kFlask},            {"chart", UiIcon::kChart},     {"search", UiIcon::kSearch},
        {"gear", UiIcon::kGear},       {"list", UiIcon::kList},              {"bell", UiIcon::kBell},       {"close", UiIcon::kClose},
        {"plus", UiIcon::kPlus},       {"minus", UiIcon::kMinus},            {"more", UiIcon::kMore},       {"refresh", UiIcon::kRefresh},
        {"chip", UiIcon::kChip},       {"cube", UiIcon::kCube},              {"gpu", UiIcon::kGpu},         {"monitor", UiIcon::kMonitor},
        {"check", UiIcon::kCheck},     {"download", UiIcon::kDownload},      {"server", UiIcon::kServer},   {"dot", UiIcon::kDot},
        {"book", UiIcon::kBook},       {"wave", UiIcon::kWave},              {"history", UiIcon::kHistory}, {"inspect", UiIcon::kInspect},
        {"keyboard", UiIcon::kKeyboard}, {"sidebar", UiIcon::kSidebar},      {"chevron-down", UiIcon::kChevronDown}, {"chevron-right", UiIcon::kChevronRight},
        {"menu", UiIcon::kMenu},       {"link", UiIcon::kLink},              {"tag", UiIcon::kTag},
        {"bookmark", UiIcon::kBookmark},
    };
    for (const auto& [n, icon] : kNames)
        if (n == name) return static_cast<int>(icon);
    return -1;
}

namespace {

// An ink by its role's name, and the bold it may bring: "muted", "accent",
// "error", "warning", "info", "hint", "added", "changed", "removed",
// "heading" (muted, bold), "strong" (bold), "text" or "" (the text's).

// A chunk's name for a file of a plugin's (as App::script_file names it):
// from the settings' folder, the data folder, or ~.
std::string chunk_dir(const std::string& dir, const std::string& config_dir, const std::string& data_dir) {
    std::string name = dir;
    if (name.starts_with(config_dir + "/")) name.erase(0, config_dir.size() + 1);
    else if (name.starts_with(data_dir + "/")) name.erase(0, data_dir.size() + 1);
    else name = tilde_path(name);
    return name;
}

std::string real_of(const std::string& path) {
    if (is_remote(path)) return {};
    char buf[PATH_MAX];
    return ::realpath(path.c_str(), buf) ? std::string(buf) : std::string();
}

// The newest stamp of the .lua files under a folder (not .git's), a few levels down.
i64 newest_lua(const std::string& dir, int depth = 0) {
    i64 best = 0;
    if (depth > 6) return 0;
    for (const FsEntry& e : fs_list(dir, FsLinks::kWorking)) {
        if (e.name.starts_with(".")) continue;
        const std::string p = dir + "/" + e.name;
        if (e.dir) best = std::max(best, newest_lua(p, depth + 1));
        else if (e.name.ends_with(".lua")) best = std::max(best, file_stamp(p));
    }
    return best;
}

}  // namespace

PluginsFeature::PluginsFeature(BufferAccess& docs, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, LspAccess& code,
                               ScriptAccess& scripts, TestAccess& tests, FrameAccess& frame, LayoutAccess& layout, InputAccess& input)
    : docs_(docs), status_(status), workspace_(workspace), build_(build), debug_(debug), code_(code), scripts_(scripts), tests_(tests), frame_(frame),
      layout_(layout), input_(input), plots_(std::make_unique<PanelPlots>()) {}
PluginsFeature::~PluginsFeature() = default;

// ---------------------------------------------------------------- loading

// A plugin's folder: its lua/ to require from (before the others'), its
// plugin/*.lua run, and the plugin known by its name from then on.
bool PluginsFeature::plugin_load_dir(const std::string& name, const std::string& dir, bool by_path) {
    if (!script_ui() || !script_ui()->L) return false;
    ScriptUi& s = *script_ui();
    {
        ScriptUi::PluginInfo* p = s.plugin(name);
        if (p && p->loaded) return true;
        if (!p) {
            s.plugins.emplace_back();
            p = &s.plugins.back();
            p->name = name;
        }
        p->dir = dir;
        p->real = real_of(dir);
        if (p->real == p->dir) p->real.clear();
        p->shown = chunk_dir(dir, s.config_dir, s.data_dir);
        p->by_path = by_path;
        if (!s.setup_now.empty() || s.depth > 0) p->by = s.setup_now;  // (loaded by a setup: it goes with that one)
        p->loaded = true;
        p->stamp = newest_lua(dir);
    }
    if (std::find(s.loaded.begin(), s.loaded.end(), name) == s.loaded.end()) s.loaded.push_back(name);
    const std::string lua = dir + "/lua";
    if (fs_kind(lua) == 2) {
        lua_State* L = s.L;
        lua_getglobal(L, "package");
        lua_getfield(L, -1, "path");
        std::string path(str_at(L, -1));
        lua_pop(L, 1);
        if (path.find(lua + "/?.lua;") == std::string::npos) {
            path = lua + "/?.lua;" + lua + "/?/init.lua;" + path;
            lua_pushlstring(L, path.data(), path.size());
            lua_setfield(L, -2, "path");
        }
        lua_pop(L, 1);
    }
    // (What it is made from kept, should a later run of it fail.)
    ScriptUi::Texts texts;
    ScriptUi::Texts* const outer = std::exchange(s.reading, &texts);
    const std::string by = std::exchange(s.setup_now, {});
    const u32 fails = s.load_fails;
    scripts_.script_run_dir(dir + "/plugin");
    s.setup_now = by;
    s.reading = outer;
    if (script_ui() && script_ui()->L && s.load_fails == fails && !s.serving) {
        if (outer) outer->insert(texts.begin(), texts.end());
        else if (const auto all = s.good.find(""); all != s.good.end())
            for (const auto& [path, text] : texts) all->second[path] = text;
        s.good[name] = std::move(texts);
    } else if (script_ui() && script_ui()->L && !s.serving && s.depth == 0 && s.good.contains(name)) {
        // (One that fails gives way to what it was when it last ran whole.)
        plugin_stop(name);
        if (!script_ui() || !script_ui()->L) return false;
        const ScriptUi::Texts was = s.good[name];
        s.serving = &was;
        plugin_load_dir(name, dir, by_path);
        s.serving = nullptr;
        status_.notify(name + ": what it had set up stays, as it was before this change", kWarn);
        return script_ui() && script_ui()->L;
    }
    if (script_ui() && script_ui()->L) scripts_.script_hook(kEvPluginLoad, 0, {}, name);
    return true;
}

// The loaded plugin a file is in ("" if none).
std::string PluginsFeature::plugin_of_path(const std::string& path) const {
    if (!script_ui()) return {};
    const std::string full = is_remote(path) ? path : full_path(path);
    for (const ScriptUi::PluginInfo& p : script_ui()->plugins) {
        if (!p.loaded) continue;
        for (const std::string* d : {&p.dir, &p.real})
            if (!d->empty() && full.size() > d->size() && full.starts_with(*d) && full[d->size()] == '/') return p.name;
    }
    return {};
}

// ---------------------------------------------------------------- taking out

void ScriptUi::vivado_sync() const {
    std::vector<VivadoOwn> own;
    for (const VivadoSaid& m : vivado_said) own.push_back({m.id, m.says, m.why});
    vivado_messages_own(own);
}

// Everything one plugin or setup made goes ("" is the user's own:
// init.lua's), and what a setup covered of another's is there again.
void PluginsFeature::plugin_teardown(const std::string& owner) {
    if (!script_ui()) return;
    ScriptUi& s = *script_ui();
    // Its tasks first: what they wait for is among what goes below, and
    // their <close> variables are closed while the rest is still there.
    scripts_.script_tasks_cancel(owner);
    if (!script_ui() || !script_ui()->L) return;
    const SetupWho who = s.who(owner);
    auto gone = [&](int& ref) { s.unref(ref); };
    // Keys, commands, snippets, handlers, timers.
    for (int fn : s.maps.clear_owned(owner, who.rank_of)) s.unref(fn);
    if (std::erase_if(s.command_asks, [&](const CommandAsk& a) { return a.owner == owner; })) s.setups_changed = true;  // (blit.keys: those left given again)
    s.pending.clear();
    s.has_exact = false;
    scripts_.script_keys_set(!s.maps.empty());
    setups::drop_owner(s.declared, who);
    setups::drop_owner(s.commands, who);
    setups::drop_owner(s.snippets, who);
    setups::drop_owner(s.postfixes, who);
    setups::drop_owner(s.handlers, who);
    scripts_.script_mask();
    std::erase_if(s.timers, [&](ScriptUi::Timer& t) {
        if (t.owner != owner) return false;
        gone(t.fn);
        return true;
    });
    // (Its language server requests' answers go nowhere; its problems leave the Problems tab.)
    std::erase_if(s.lsp_asks, [&](auto& a) {
        if (a.second.owner != owner) return false;
        gone(a.second.fn);
        return true;
    });
    std::erase_if(s.diag_sets, [&](const auto& d) {
        if (d.second != owner) return false;
        build_.build_forget(ScriptUi::kDiagIds | static_cast<u64>(d.first));
        return true;
    });
    // Programs: stopped, and nothing more heard of them.
    for (auto it = s.job_calls.begin(); it != s.job_calls.end();) {
        if (it->second.owner != owner) {
            ++it;
            continue;
        }
        if (it->first >= ScriptUi::kThereFirst) s.there_runs.erase(it->first);
        else if (s.jobs) s.jobs->stop(it->first);
        gone(it->second.out), gone(it->second.err), gone(it->second.exit);
        it = s.job_calls.erase(it);
    }
    // Files watched, connections.
    std::erase_if(s.lives, [&](ScriptUi::Live& l) {
        if (l.owner != owner) return false;
        gone(l.fn);
        return true;
    });
    // Its steps in pipes, and the pipes it offers. (What it keeps on disk stays.)
    if (setups::drop_owner(s.pipe_steps, who)) std::ranges::stable_sort(s.pipe_steps, {}, &ScriptUi::PipeStep::order);
    std::erase_if(s.pipe_offers, [&](const ScriptUi::PipeOffer& p) { return p.owner == owner; });
    // Boxes, a picker of its own, the status text, marks.
    std::erase_if(s.floats, [&](const ScriptUi::Float& f) { return f.owner == owner; });
    if (s.pick_fn != LUA_NOREF && s.pick_owner == owner) {
        const int fn = s.pick_fn, items = s.pick_items;
        s.pick_fn = s.pick_items = LUA_NOREF;  // (shut without calling anything)
        scripts_.find_drop_script();
        int f = fn, i = items;
        gone(f), gone(i);
        s.pick_unref();
    }
    if (s.status_owner == owner && !owner.empty()) scripts_.script_status_clear(), s.status_owner.clear();
    std::vector<u32> nss;
    for (size_t i = 0; i < s.ns_owners.size(); ++i)
        if (s.ns_owners[i] == owner) nss.push_back(static_cast<u32>(i + 1));
    if (!nss.empty()) {
        for (auto& [doc, list] : s.marks) std::erase_if(list, [&](const ScriptUi::Mark& m) { return std::ranges::find(nss, m.ns) != nss.end(); });
        ++s.marks_gen, ++s.puts_gen;
    }
    // What gives marks for the lines on show, and the documents of an
    // address (those stay open, as they are: appscriptdocs.cpp).
    setups::drop_owner(s.mark_sources, who);
    setups::drop_owner(s.doc_sources, who);
    // The Build tab's systems and patterns, the Tests tab's runners, the New project tab's kinds.
    bool builds = setups::drop_owner(s.build_hooks, who);
    builds = setups::drop_owner(s.build_hidden, who) || builds;
    bool runners = setups::drop_owner(s.test_runners, who);
    runners = setups::drop_owner(s.test_hidden, who) || runners;
    setups::drop_owner(s.build_matchers, who);
    setups::drop_owner(s.project_hooks, who);
    setups::drop_owner(s.project_hidden, who);
    setups::drop_owner(s.serial_decoders, who);
    setups::drop_owner(s.wave_translators, who);
    setups::drop_owner(s.debug_views, who);
    if (setups::drop_owner(s.vivado_said, who)) s.vivado_sync();
    // Panels (the one on show gives way to Files, or shuts; where it covered
    // another's, that one is shown in its place), buttons, items, menu keys.
    std::string again;
    for (const ScriptUi::Panel& p : s.panels) {
        if (p.owner != owner) continue;
        if (std::ranges::any_of(s.panels.under, [&](const auto& u) { return u.by == owner && u.item.id == p.id && u.item.owner != owner; }) && script_panel_shown(p.id)) again = p.id;
        if (scripts_.panel_script_id() == p.id) scripts_.panel_close_script(p.id, false);
        if (scripts_.right_script_id() == p.id) scripts_.right_script_close();
    }
    if (setups::drop_owner(s.panels, who)) {
        for (ScriptUi::Panel& p : s.panels)
            if (p.shown && !script_panel_shown(p.id)) p.shown = p.rendered = false;
        ++s.panels_gen;
        script_plots_sweep();
    }
    setups::drop_owner(s.toolbar, who);
    if (setups::drop_owner(s.status_items, who)) ++s.status_gen;
    if (setups::drop_owner(s.menu_keys, who)) ++s.menu_gen;
    const size_t decos = s.tree_decos.size() + s.tree_under.size();
    std::erase_if(s.tree_decos, [&](const auto& kv) { return kv.second.owner == owner; });
    std::erase_if(s.tree_under, [&](ScriptUi::DecoUnder& u) {
        if (u.deco.owner == owner) return true;
        if (u.by != owner) return false;
        if (const auto there = s.tree_decos.find(u.path); there == s.tree_decos.end()) {
            s.tree_decos[u.path] = std::move(u.deco);
        } else if (s.rank(there->second.owner) > s.rank(u.deco.owner)) {
            u.by = there->second.owner;
            return false;
        }
        return true;
    });
    if (decos != s.tree_decos.size() + s.tree_under.size()) ++s.tree_gen;
    setups::drop_owner(s.sources, who);
    for (const auto& [id, by] : std::vector(s.docs))  // (its documents shut: they were its to fill)
        if (by == owner) layout_.doc_close_forced(id);
    std::erase_if(s.docs, [&](const auto& d) { return d.second == owner; });
    setups::drop_owner(s.context_items, who);
    // Its settings: what is left is put into effect.
    std::vector<std::string> keys;
    for (const auto& [key, by] : s.setting_owners)
        if (by == owner) keys.push_back(key);
    for (const std::string& k : keys) s.setting_owners.erase(k);
    if (!keys.empty()) scripts_.script_settings_forget(keys);
    if (builds) build_.build_changed();
    if (runners) tests_.tests_changed();
    if (!again.empty() && s.panel(again)) script_panel_show(again, false);
    status_.redraw();
}

namespace {

// Modules required from a folder are required afresh: package.loaded's
// entries whose file (as package.searchpath finds it) is under it go.
void unrequire(lua_State* L, const std::vector<std::string>& dirs) {
    lua_getglobal(L, "package");
    if (!lua_istable(L, -1)) return lua_pop(L, 1);
    const int pkg = lua_gettop(L);
    lua_getfield(L, pkg, "loaded");
    lua_getfield(L, pkg, "path");
    lua_getfield(L, pkg, "searchpath");
    const int loaded = pkg + 1, path = pkg + 2, search = pkg + 3;
    std::vector<std::string> names;
    if (lua_istable(L, loaded) && lua_isfunction(L, search)) {
        lua_pushnil(L);
        while (lua_next(L, loaded)) {
            lua_pop(L, 1);
            if (lua_type(L, -1) != LUA_TSTRING) continue;
            lua_pushvalue(L, search);
            lua_pushvalue(L, -2);
            lua_pushvalue(L, path);
            if (lua_pcall(L, 2, 1, 0) == LUA_OK && lua_type(L, -1) == LUA_TSTRING) {
                const std::string_view file = str_at(L, -1);
                for (const std::string& d : dirs)
                    if (!d.empty() && file.size() > d.size() && file.starts_with(d) && file[d.size()] == '/') names.emplace_back(str_at(L, -2));
            }
            lua_pop(L, 1);
        }
        for (const std::string& n : names) {
            lua_pushnil(L);
            lua_setfield(L, loaded, n.c_str());
        }
    }
    lua_settop(L, pkg - 1);
}

}  // namespace

bool PluginsFeature::plugin_unload(const std::string& name) {
    if (!script_ui() || !script_ui()->L) return false;
    ScriptUi& s = *script_ui();
    const ScriptUi::PluginInfo* p = s.plugin(name);
    if (!p || !p->loaded) return false;
    if (s.depth > 0 || s.held) {  // (not from inside a script: once it has finished)
        if (std::ranges::find(s.unload_wanted, name) == s.unload_wanted.end()) s.unload_wanted.push_back(name);
        return true;
    }
    plugin_stop(name);
    return true;
}

// The plugin stopped: told (PluginUnload, its on_unload functions), then
// everything of it gone, and its modules forgotten. Its state() stays.
void PluginsFeature::plugin_stop(const std::string& name) {
    ScriptUi& s = *script_ui();
    s.plugin_fails.erase(name);  // (loaded again, it starts afresh)
    lua_State* L = s.L;
    scripts_.script_fire_hook(kEvPluginUnload, 0, {}, name);
    if (!script_ui() || script_ui()->L != L) return;
    if (ScriptUi::PluginInfo* p = s.plugin(name)) {
        const std::vector<int> calls = std::exchange(p->on_unload, {});
        for (int fn : calls) {
            if (!script_ui() || script_ui()->L != L) return;
            lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
            scripts_.script_call(0, 0, (name + ": on_unload").c_str());
            luaL_unref(L, LUA_REGISTRYINDEX, fn);
        }
    }
    if (!script_ui() || script_ui()->L != L) return;
    plugin_teardown(name);
    if (ScriptUi::PluginInfo* p = s.plugin(name)) {
        unrequire(L, {p->dir, p->real});
        p->loaded = false;
    }
    std::erase(s.loaded, name);
}

// The plugin's files run again, after all of it was taken out. What it had
// on show (its panel) is shown again if the new run makes it again.
// (The name a copy: it is often one of the list of plugins, which loading one may move.)
bool PluginsFeature::plugin_reload(std::string name, bool announce) {
    if (!script_ui() || !script_ui()->L) return false;
    ScriptUi& s = *script_ui();
    const ScriptUi::PluginInfo* p = s.plugin(name);
    if (!p) return false;
    if (s.depth > 0 || s.held) {
        if (std::ranges::find(s.reload_wanted, name) == s.reload_wanted.end()) s.reload_wanted.push_back(name);
        return true;
    }
    const std::string dir = p->dir;
    const bool by_path = p->by_path;
    const u32 errors = s.errors;
    // One that does not parse changes nothing.
    if (p->loaded && s.good.contains(name))
        for (const FsEntry& e : fs_list(dir + "/plugin", FsLinks::kWorking)) {
            if (e.dir || !e.name.ends_with(".lua")) continue;
            if (const std::string wrong = s.parse_wrong(dir + "/plugin/" + e.name); !wrong.empty()) {
                s.plugin(name)->stamp = newest_lua(dir);
                status_.notify(wrong, kError);
                status_.notify(name + ": what it had set up stays", kWarn);
                return true;
            }
        }
    // What of it is on show, to show again.
    std::string left, right;
    bool left_focus = false;
    if (const std::string id = scripts_.panel_script_id(); !id.empty() && script_panel_shown(id))
        if (const ScriptUi::Panel* q = s.panel(id); q && q->owner == name) left = q->id, left_focus = layout_.panel_keys();
    if (const std::string id = scripts_.right_script_shown(); !id.empty())
        if (const ScriptUi::Panel* q = s.panel(id); q && q->owner == name) right = q->id;
    struct Kept {
        std::string id;
        u32 sel, top;
    };
    std::vector<Kept> kept;
    for (const ScriptUi::Panel& q : s.panels)
        if (q.owner == name) kept.push_back({q.id, q.sel, q.top});
    if (p->loaded) plugin_stop(name);
    if (!script_ui() || !script_ui()->L) return false;
    plugin_load_dir(name, dir, by_path);
    if (!script_ui() || !script_ui()->L) return false;
    for (const Kept& k : kept)
        if (ScriptUi::Panel* q = script_ui()->panel(k.id)) q->sel = k.sel, q->top = k.top;
    if (!left.empty() && script_ui()->panel(left)) script_panel_show(left, left_focus);
    if (!right.empty() && script_ui()->panel(right)) script_panel_show(right, false);
    if (announce && script_ui() && script_ui()->errors == errors) status_.notify("Reloaded " + name);
    status_.redraw();
    return true;
}

// Reloads and unloads asked for while a script ran: now.
void PluginsFeature::plugin_pending() {
    ScriptUi& s = *script_ui();
    const std::vector<std::string> unload = std::exchange(s.unload_wanted, {});
    const std::vector<std::string> reload = std::exchange(s.reload_wanted, {});
    for (const std::string& n : unload)
        if (script_ui() && script_ui()->L) plugin_unload(n) && (status_.notify("Unloaded " + n), true);
    for (const std::string& n : reload)
        if (script_ui() && script_ui()->L) plugin_reload(n);
}

// Plugins whose files changed on disk while blit was in the background: each run again.
bool PluginsFeature::plugin_check_disk() {
    if (!script_ui() || !script_ui()->L) return false;
    std::vector<std::string> changed;
    for (const ScriptUi::PluginInfo& p : script_ui()->plugins)
        if (p.loaded && newest_lua(p.dir) != p.stamp) changed.push_back(p.name);
    for (const std::string& n : changed)
        if (script_ui() && script_ui()->L) plugin_reload(n);
    return !changed.empty();
}

// :PlugReload [name], :PlugUnload [name], :PlugLoad name-or-folder.
void PluginsFeature::plugin_commands() {
    ScriptUi& s = *script_ui();
    auto own = [&](const char* name, const char* desc, const char* nargs, std::function<void(const std::string&)> run) {
        ScriptUi::Command c;
        c.name = name;
        c.desc = desc;
        c.nargs = nargs;
        c.native = std::move(run);
        s.commands.push_back(std::move(c));
    };
    own("PlugReload", "Run a plugin again, clean (no name: choose)", "?", [this](const std::string& arg) {
        const std::string name = std::string(str_trim(arg, " "));
        if (name.empty()) return plugin_choose(0);
        if (!plugin_reload(name)) status_.notify("No plugin " + name, kError);
    });
    own("PlugUnload", "Take a plugin out, and all it set up (no name: choose)", "?", [this](const std::string& arg) {
        const std::string name = std::string(str_trim(arg, " "));
        if (name.empty()) return plugin_choose(1);
        if (!plugin_unload(name)) status_.notify("No plugin " + name + " is loaded", kError);
        else if (script_ui() && script_ui()->depth == 0) status_.notify("Unloaded " + name);
    });
    own("PlugLoad", "Load a plugin by its name, or from a folder", "1", [this](const std::string& arg) {
        const std::string what = std::string(str_trim(arg, " "));
        if (what.empty() || !script_ui()) return;
        std::string err;
        ScriptUi& now = *script_ui();
        std::string by = std::exchange(now.setup_now, now.depth == 0 && now.session() ? std::string(ScriptUi::kSession) : now.setup_now);  // (typed in a temporary session: that one's)
        if (!plugin_load_named(what, {}, &err)) status_.notify(err, kError);
        now.setup_now = std::move(by);
    });
}

// A plugin by its name (in the plugins folder) or its folder: loaded, or
// run again if it is already. False, with why, if there is no such plugin.
bool PluginsFeature::plugin_load_named(const std::string& what, const std::string& as, std::string* err) {
    if (!scripts_.script_ensure()) return false;
    ScriptUi& s = *script_ui();
    const bool is_path = what.find('/') != std::string::npos || what.starts_with("~") || what.starts_with(".");
    std::string dir, name = as;
    if (is_path) {
        dir = full_path(from_tilde(what));
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        if (name.empty()) name = base_name(dir);
    } else {
        dir = plugins_dir(s.data_dir) + "/" + what;
        if (name.empty()) name = what;
    }
    if (fs_kind(dir) != 2) {
        if (err) *err = "No plugin folder " + dir;
        return false;
    }
    // The same folder by another name (a link in plugins/): that one again.
    const std::string real = real_of(dir);
    for (const ScriptUi::PluginInfo& p : s.plugins)
        if (p.loaded && (p.dir == dir || (!real.empty() && (p.real == real || p.dir == real)))) return plugin_reload(p.name);
    if (const ScriptUi::PluginInfo* p = s.plugin(name); p && p->loaded) {
        if (p->dir != dir) {
            if (err) *err = "A plugin named " + name + " is loaded already, from " + p->dir;
            return false;
        }
        return plugin_reload(name);
    }
    plugin_load_dir(name, dir, is_path);
    if (script_ui() && script_ui()->L) status_.notify("Loaded " + name);
    return true;
}

// A picker of the plugins: the one chosen reloaded (0) or unloaded (1).
void PluginsFeature::plugin_choose(int what) {
    if (!script_ui() || !script_ui()->L || !scripts_.script_lib("plugin", "_choose")) return;
    lua_pushinteger(script_ui()->L, what);
    scripts_.script_call(1, 0, "PlugReload");
}

// ---------------------------------------------------------------- panels

u64 PluginsFeature::script_panels_gen() const { return script_ui() ? script_ui()->panels_gen : 0; }

u32 PluginsFeature::script_panel_count(bool right) const {
    if (!script_ui()) return 0;
    u32 n = 0;
    for (const ScriptUi::Panel& p : script_ui()->panels) n += p.right == right;
    return n;
}

namespace {
// The panels of a side, in their order (then as added).
std::vector<const ScriptUi::Panel*> side_panels(const ScriptUi& s, bool right) {
    std::vector<const ScriptUi::Panel*> out;
    for (const ScriptUi::Panel& p : s.panels)
        if (p.right == right) out.push_back(&p);
    std::ranges::stable_sort(out, [](const auto* a, const auto* b) { return a->order < b->order; });
    return out;
}
}  // namespace

std::string PluginsFeature::script_panel_id(bool right, u32 i) const {
    if (!script_ui()) return {};
    const auto list = side_panels(*script_ui(), right);
    return i < list.size() ? list[i]->id : std::string();
}

std::string PluginsFeature::script_panel_title(const std::string& id) const {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    return p ? p->title : std::string();
}

std::string PluginsFeature::script_panel_icon(const std::string& id) const {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    return p ? p->icon : std::string();
}

std::string PluginsFeature::script_panel_badge(const std::string& id, u32* ink) const {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return {};
    if (ink) *ink = p->badge_ink;
    return p->badge;
}

u32 PluginsFeature::script_panel_actions(const std::string& id, std::vector<std::pair<std::string, std::string>>* out) const {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return 0;
    if (out)
        for (const ScriptUi::Panel::Action& a : p->actions) out->emplace_back(a.icon, a.tip);
    return static_cast<u32>(p->actions.size());
}

bool PluginsFeature::script_panel_shown(const std::string& id) const {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return false;
    if (p->right) return scripts_.right_script_shown() == id;
    return scripts_.panel_script_showing(id);
}

// Shown (its side panel tab, or its tool window), and drawn from its render function.
bool PluginsFeature::script_panel_show(const std::string& id, bool focus) {
    ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return false;
    if (p->right) {
        if (scripts_.right_script_shown() != id) scripts_.right_show_script(id);
        if (focus) layout_.right_focus(true);
    } else {
        scripts_.panel_open_script(id, focus);
    }
    if (!p->rendered) script_panel_render(id, true);
    script_panels_seen();
    status_.redraw();
    return true;
}

bool PluginsFeature::script_panel_hide(const std::string& id) {
    ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p || !script_panel_shown(id)) return false;
    if (p->right) layout_.right_close();
    else scripts_.panel_close_script(id, true);
    script_panels_seen();
    status_.redraw();
    return true;
}

// PanelShow and PanelHide (and the panel's own show and hide functions) for
// those whose showing changed since they were last looked at; a panel shown
// is drawn afresh from its render function.
void PluginsFeature::script_panels_seen() {
    script_plots_sweep();
    if (!script_ui() || !script_ui()->L) return;
    ScriptUi& s = *script_ui();
    lua_State* L = s.L;
    std::vector<std::pair<std::string, bool>> changed;
    for (ScriptUi::Panel& p : s.panels) {
        const bool on = script_panel_shown(p.id);
        if (on == p.shown) continue;
        p.shown = on;
        if (!on) p.rendered = false;  // (drawn afresh when it shows again)
        changed.emplace_back(p.id, on);
    }
    for (const auto& [id, on] : changed) {
        if (!script_ui() || script_ui()->L != L) return;
        ScriptUi::Panel* p = script_ui()->panel(id);
        if (!p) continue;
        if (on && !p->rendered) script_panel_render(id, true);
        if (!script_ui() || script_ui()->L != L) return;
        p = script_ui()->panel(id);
        if (p && (on ? p->on_show : p->on_hide) != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, on ? p->on_show : p->on_hide);
            scripts_.script_call(0, 0, (id + (on ? ": show" : ": hide")).c_str());
        }
        if (!script_ui() || script_ui()->L != L) return;
        scripts_.script_hook(on ? kEvPanelShow : kEvPanelHide, 0, {}, id);
    }
}

// The rows of a Lua list (strings, or tables of a row's fields) into the panel's.
void script_panel_rows(lua_State* L, int t, ScriptUi::Panel& p) {
    p.rows.clear();
    t = lua_absindex(L, t);
    const lua_Unsigned n = lua_istable(L, t) ? lua_rawlen(L, t) : 0;
    for (lua_Unsigned i = 1; i <= n; ++i) {
        ScriptUi::PanelRow r;
        const int type = lua_rawgeti(L, t, static_cast<lua_Integer>(i));
        if (type == LUA_TSTRING || type == LUA_TNUMBER) {
            r.text = std::string(str_at(L, -1));
        } else if (type == LUA_TTABLE) {
            r.text = field_str(L, -1, "text");
            std::tie(r.ink, r.style) = ink_style_named(field_str(L, -1, "ink"));
            r.heading = field_bool(L, -1, "heading", false);
            if (r.heading && field_str(L, -1, "ink").empty()) r.ink = kInkMuted, r.style = Font::kBold;
            r.icon = field_str(L, -1, "icon");
            r.icon_ink = ink_style_named(field_str(L, -1, "icon_ink")).first;
            r.detail = field_str(L, -1, "detail");
            const std::string di = field_str(L, -1, "detail_ink", "muted");
            r.detail_ink = ink_style_named(di).first;
            r.indent = static_cast<u32>(std::clamp<i64>(field_int(L, -1, "indent", 0), 0, 16));
            if (field(L, -1, "spans") == LUA_TTABLE) {
                const int st = lua_gettop(L);
                const lua_Unsigned m = lua_rawlen(L, st);
                for (lua_Unsigned k = 1; k <= m; ++k) {
                    const int kt = lua_rawgeti(L, st, static_cast<lua_Integer>(k));
                    if (kt == LUA_TSTRING) {
                        r.spans.push_back({std::string(str_at(L, -1)), {r.ink, r.style}});
                    } else if (kt == LUA_TTABLE) {
                        std::string text;
                        if (lua_rawgeti(L, -1, 1) == LUA_TSTRING) text = std::string(str_at(L, -1));
                        lua_pop(L, 1);
                        if (text.empty()) text = field_str(L, -1, "text");
                        std::string in;
                        if (lua_rawgeti(L, -1, 2) == LUA_TSTRING) in = std::string(str_at(L, -1));
                        lua_pop(L, 1);
                        if (in.empty()) in = field_str(L, -1, "ink");
                        r.spans.push_back({text, ink_style_named(in)});
                    }
                    lua_pop(L, 1);
                }
                if (r.text.empty())
                    for (const auto& sp : r.spans) r.text += sp.first;
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (type == LUA_TTABLE) {
            lua_rawgeti(L, t, static_cast<lua_Integer>(i));
            const int row = lua_gettop(L);
            if (field(L, row, "plot") != LUA_TNIL) {
                auto plot = std::make_shared<NumPlot>();
                if (num_plot_at(L, row + 1, 0, "its plot", plot.get())) {
                    // (Its title over it, where the row says nothing itself.)
                    if (r.text.empty() && r.spans.empty() && !plot->title.empty()) r.text = plot->title;
                    r.plot = std::move(plot);
                } else {
                    r.plot_wrong = script::g_err;
                }
                r.plot_lines = r.plot ? static_cast<u32>(std::clamp<i64>(field_int(L, row, "height", 8), 3, 40)) : 1;
            }
            lua_settop(L, row - 1);
        }
        // (One line each: a line break ends it.)
        if (const size_t nl = r.text.find('\n'); nl != std::string::npos) r.text.resize(nl);
        p.rows.push_back(std::move(r));
    }
    // The row chosen: one that can be (not a heading), the nearest after it, else before.
    if (p.rows.empty()) return;
    if (p.sel >= p.rows.size()) p.sel = static_cast<u32>(p.rows.size() - 1);
    if (!p.rows[p.sel].heading) return;
    for (u32 i = p.sel; i < p.rows.size(); ++i)
        if (!p.rows[i].heading) return void(p.sel = i);
    for (u32 i = p.sel; i-- > 0;)
        if (!p.rows[i].heading) return void(p.sel = i);
}

// The rows from its first shown on that fit in so many lines (at least
// one); the first shown, for the last to be in view.
namespace {
u32 rows_that_fit(const ScriptUi::Panel& p, u32 from, u32 lines) {
    u32 n = 0, used = 0;
    for (u32 i = from; i < p.rows.size() && used + p.rows[i].lines() <= lines; ++i) used += p.rows[i].lines(), ++n;
    return std::max(n, 1u);
}
u32 top_for_last(const ScriptUi::Panel& p, u32 last, u32 lines) {
    u32 top = last, used = p.rows[last].lines();
    while (top > 0 && used + p.rows[top - 1].lines() <= lines) used += p.rows[--top].lines();
    return top;
}
}  // namespace

// Its render function called (when it has one: on show, when it is asked
// to be drawn afresh) and what it gives taken as its rows.
void PluginsFeature::script_panel_render(const std::string& id, bool force) {
    if (!script_ui() || !script_ui()->L) return;
    ScriptUi& s = *script_ui();
    ScriptUi::Panel* p = s.panel(id);
    if (!p || (p->rendered && !force) || s.held) return;  // (stopped by the debugger: drawn once it goes on)
    p->rendered = true;
    if (p->render == LUA_NOREF || s.rendering == id) return;
    lua_State* L = s.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, p->render);
    s.rendering = id;
    const bool ok = scripts_.script_call(0, 1, (id + ": render").c_str());
    if (script_ui() && script_ui()->L == L) script_ui()->rendering.clear();
    if (!ok) return;
    if (!script_ui() || script_ui()->L != L) return;
    p = script_ui()->panel(id);
    if (p && lua_istable(L, -1)) {
        script_ui()->unref(p->rows_ref);
        lua_pushvalue(L, -1);
        p->rows_ref = luaL_ref(L, LUA_REGISTRYINDEX);
        script_panel_rows(L, -1, *p);
        ++script_ui()->panels_gen;
        status_.redraw();
    }
    lua_pop(L, 1);
}

namespace {
bool chosen_ok(const ScriptUi::Panel& p, u32 i) { return i < p.rows.size() && !p.rows[i].heading; }
// The next row the arrows may stop on from `from`, going `by` (±1); `from` if none.
u32 step_row(const ScriptUi::Panel& p, u32 from, int by) {
    const i64 n = static_cast<i64>(p.rows.size());
    for (i64 i = static_cast<i64>(from) + by; i >= 0 && i < n; i += by)
        if (chosen_ok(p, static_cast<u32>(i))) return static_cast<u32>(i);
    return from;
}
}  // namespace

// One of its functions with a row: open (0, Enter or a double click),
// select (1, the row chosen changed), menu (2, a right click or m), or a
// key's (3 + its index). The function gets the row as the rows had it and
// its number (from 1).
void PluginsFeature::script_panel_call(const std::string& id, int which, u32 row) {
    if (!script_ui() || !script_ui()->L) return;
    ScriptUi& s = *script_ui();
    ScriptUi::Panel* p = s.panel(id);
    if (!p) return;
    int fn = which == 0 ? p->open : which == 1 ? p->select : which == 2 ? p->menu : LUA_NOREF;
    if (which >= 3 && static_cast<size_t>(which - 3) < p->keys.size()) fn = p->keys[static_cast<size_t>(which - 3)].fn;
    if (fn == LUA_NOREF) return;
    lua_State* L = s.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
    const bool has_row = row < p->rows.size();
    if (has_row && p->rows_ref != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, p->rows_ref);
        lua_rawgeti(L, -1, static_cast<lua_Integer>(row) + 1);
        lua_remove(L, -2);
    } else {
        lua_pushnil(L);
    }
    if (has_row) lua_pushinteger(L, static_cast<lua_Integer>(row) + 1);
    else lua_pushnil(L);
    const char* what = which == 0 ? ": open" : which == 1 ? ": select" : which == 2 ? ": menu" : ": key";
    if (which != 2) {
        scripts_.script_call(2, 0, (id + what).c_str());
        status_.redraw();
        return;
    }
    // A menu: what it gives back is offered in the picker ({ {label, fn}, ... }
    // or { {label =, run =}, ... }); what is chosen is called with the row.
    if (!scripts_.script_call(2, 1, (id + what).c_str())) return;
    if (!script_ui() || script_ui()->L != L) return;
    if (lua_istable(L, -1) && lua_rawlen(L, -1) > 0 && scripts_.script_lib("panel", "_menu")) {
        lua_insert(L, -2);  // (_menu, items)
        p = script_ui()->panel(id);
        if (p && row < p->rows.size() && p->rows_ref != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, p->rows_ref);
            lua_rawgeti(L, -1, static_cast<lua_Integer>(row) + 1);
            lua_remove(L, -2);
        } else {
            lua_pushnil(L);
        }
        lua_pushinteger(L, static_cast<lua_Integer>(row) + 1);
        lua_pushlstring(L, id.data(), id.size());
        scripts_.script_call(4, 0, (id + ": menu").c_str());
    } else {
        lua_pop(L, 1);
    }
    status_.redraw();
}

void PluginsFeature::script_panel_act(const std::string& id, int action) {
    if (!script_ui() || !script_ui()->L) return;
    ScriptUi::Panel* p = script_ui()->panel(id);
    if (!p || action < 0 || static_cast<size_t>(action) >= p->actions.size()) return;
    lua_State* L = script_ui()->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, p->actions[static_cast<size_t>(action)].fn);
    if (p->sel < p->rows.size() && p->rows_ref != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, p->rows_ref);
        lua_rawgeti(L, -1, static_cast<lua_Integer>(p->sel) + 1);
        lua_remove(L, -2);
        lua_pushinteger(L, static_cast<lua_Integer>(p->sel) + 1);
    } else {
        lua_pushnil(L);
        lua_pushnil(L);
    }
    scripts_.script_call(2, 0, (id + ": action").c_str());
    status_.redraw();
}

// The side panel's tab of a plugin's, in its cells: an optional line over
// the rows, the rows (each indented, an icon, its text or pieces of it,
// what more there is after it), the chosen one lit, and a hint line at the
// foot. (The tab bar, row 0, is the panel's.)
void PluginsFeature::script_panel_draw(const std::string& id, TextBox& box, bool focused, std::vector<ScriptIcon>* icons) {
    Font& font = frame_.font();
    const u32 cols = box.cols, rows = box.rows;
    ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) {
        if (rows > 1) put(box, font, 1, 0, fit_text("This panel is gone", cols), ink::kMuted);
        return;
    }
    u32 y0 = 1;
    if (!p->subtitle.empty() && rows > 2) put(box, font, y0++, 0, fit_text(p->subtitle, cols), ink::kMuted);
    std::vector<Hint> hints;
    for (const auto& [k, what] : p->hints) hints.emplace_back(k, what);
    const bool hinted = !hints.empty() && rows > y0 + 3;
    const u32 bottom = hinted ? rows - 1 : rows;
    p->list_y = y0;
    p->plots.clear();
    p->body = bottom > y0 ? bottom - y0 : 0;
    const u32 n = static_cast<u32>(p->rows.size());
    if (n == 0) {
        if (y0 < bottom) put(box, font, y0, 0, fit_text(p->empty.empty() ? std::string("Nothing here") : p->empty, cols), ink::kMuted);
    } else {
        if (!chosen_ok(*p, p->sel)) {
            const u32 next = step_row(*p, std::min(p->sel, n - 1), 1);
            p->sel = chosen_ok(*p, next) ? next : step_row(*p, std::min(p->sel, n - 1), -1);
        }
        p->top = std::min({p->top, p->sel, top_for_last(*p, n - 1, p->body)});
        p->top = std::max(p->top, top_for_last(*p, p->sel, p->body));
        for (u32 i = p->top, line = 0; line < p->body && i < n; line += p->rows[i++].lines()) {
            const ScriptUi::PanelRow& row = p->rows[i];
            const u32 y = y0 + line, left = p->body - line;  // (the lines left for it)
            const bool chosen = i == p->sel;
            const auto lit = [&](u32 at) {
                if (focused) box.select_row(at);
                else
                    for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(at) * cols + k] |= kCellHover;
            };
            // Its plot, under its text: a picture over these cells (script_panel_pictures).
            if (row.plot_lines && left > row.text_lines()) {
                const u32 at = y + row.text_lines(), lines = std::min(row.plot_lines, left - row.text_lines()), c0 = std::min(cols / 2, row.indent * 2);
                std::string said = row.plot_wrong;
                if (row.plot) {
                    p->plots.push_back({i, at, c0, cols - c0, row.plot_lines, lines});
                    said = plots_->why(id, i);
                    if (said.empty() && !plots_->made(id, i)) said = "Plotting\xE2\x80\xA6";
                }
                put(box, font, at, c0, fit_text(said, cols - c0), ink::kMuted);
                if (chosen && !row.text_lines())
                    for (u32 k = 0; k < lines * cols; ++k) box.cells[static_cast<size_t>(at) * cols + k] |= kCellHover;  // (not a chosen row's colour, which the lines would be hard to read on)
            }
            if (!row.text_lines()) continue;
            u32 x = std::min(cols / 2, row.indent * 2);
            if (!row.icon.empty() && x + 3 < cols) {
                // An icon of blit's by its name (in the studio frame), else the name's first letter.
                const int ui = icons ? ui_icon_named(row.icon) : -1;
                const u32 in = row.icon_ink ? row.icon_ink : row.ink;
                if (ui >= 0) icons->push_back({y, x, ui, in});
                else put(box, font, y, x, row.icon.substr(0, decode_utf8(reinterpret_cast<const u8*>(row.icon.data()), row.icon.size()).len), Ink{in, 0});
                x += 3;
            }
            const u32 dw = row.detail.empty() ? 0 : width_of(row.detail);
            const u32 room = cols > x ? cols - x : 0;
            const u32 text_room = dw && room > dw + 8 ? room - dw - 2 : room;
            if (!row.spans.empty()) {
                u32 c = x;
                for (const auto& [text, in] : row.spans) {
                    if (c >= x + text_room) break;
                    c = put(box, font, y, c, fit_text(text, x + text_room - c), Ink{in.first, in.second});
                }
            } else {
                put(box, font, y, x, fit_text(row.text, text_room), Ink{row.ink, row.style});
            }
            if (dw && room > dw + 8) put(box, font, y, cols - dw, row.detail, Ink{row.detail_ink, 0});
            else if (dw && room > 12 && width_of(row.text) + 3 < room)
                put(box, font, y, x + width_of(row.text) + 2, fit_text(row.detail, room - width_of(row.text) - 2), Ink{row.detail_ink, 0});
            if (chosen) lit(y);
        }
    }
    if (hinted) {
        const std::vector<Hint> fit = fit_hints(hints, cols, font);
        put_hints(box, font, rows - 1, 0, fit);
    }
}

// A row's plot (from 0), a picture in this place of the window (pixels),
// kept inside `clip`, over the popups so far. False when there is none to
// show yet, or ever: what is said in its place.
bool PluginsFeature::script_panel_plot(const std::string& id, u32 row, FrameDesc& fd, int x, int y, int w, int h, const int* clip, std::string* said) {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p || row >= p->rows.size()) return false;
    *said = p->rows[row].plot_wrong;
    if (!p->rows[row].plot || w <= 0 || h <= 0) return false;
    ChartLooks looks;
    const Font& font = frame_.font();
    looks.density = std::max(1.0f, frame_.density());
    looks.size = font.px() / looks.density * 0.72f;
    looks.font_path = font.path(), looks.font_index = font.index();
    const float* bg = frame_.frame_theme().popup_bg;
    md_ink_colours(frame_.theme_colors(), bg, looks.pal.ink);
    std::copy(bg, bg + 3, looks.pal.bg);
    const PanelPlots::Shown at = plots_->at(frame_.renderer(), id, row, p->rows[row].plot, w, h, looks);
    *said = !at.why.empty() ? at.why : "Plotting\xE2\x80\xA6";
    if (!at.image || fd.picture_count >= std::size(fd.pictures)) return false;
    PictureDraw& d = fd.pictures[fd.picture_count++];
    d = PictureDraw{};
    d.image = at.image;
    // (One made for another size, until its own is there: as it is, not stretched.)
    d.rect[0] = static_cast<float>(x), d.rect[1] = static_cast<float>(y);
    d.rect[2] = static_cast<float>(x + at.w), d.rect[3] = static_cast<float>(y + at.h);
    d.clip[0] = std::max(clip[0], x), d.clip[1] = std::max(clip[1], y), d.clip[2] = std::min(clip[2], x + w), d.clip[3] = std::min(clip[3], y + h);
    d.after = fd.popup_count;
    d.clear = true;
    return true;
}

// The side panel's plots over its cells, whose first is at (x, y).
void PluginsFeature::script_panel_pictures(const std::string& id, FrameDesc& fd, int x, int y, int cw, int ch, const int* clip) {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return;
    std::string said;  // (in the cells already)
    for (const ScriptUi::Panel::PlotAt& at : p->plots) {
        const int top = y + static_cast<int>(at.line) * ch;
        const int in[4] = {clip[0], clip[1], clip[2], std::min(clip[3], top + static_cast<int>(at.shown) * ch)};  // (one past the last row is cut there, not made smaller)
        script_panel_plot(id, at.row, fd, x + static_cast<int>(at.col) * cw + cw / 2, top, static_cast<int>(at.cols) * cw - cw, static_cast<int>(at.lines) * ch, in, &said);
    }
}

void PluginsFeature::script_plots_done() {
    plots_->take(frame_.renderer());
    if (script_ui()) ++script_ui()->panels_gen;  // (what the cells say in a plot's place)
    status_.redraw();
}

bool PluginsFeature::script_plots_busy() const { return plots_->busy(); }

// The pictures of plots that have gone from their panels let go of.
void PluginsFeature::script_plots_sweep() {
    if (!plots_->count()) return;
    plots_->sweep(frame_.renderer(), [this](const std::string& id, u32 row) {
        const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
        return p && row < p->rows.size() && p->rows[row].plot;
    });
}

// Keys while its tab (or tool window) has the keyboard: Up and Down (and j
// and k, gg and G, which the panel makes those) choose a row, Enter opens
// it, m (unless its keys have m) its menu; and its own keys. Typed text
// comes to script_panel_text.
bool PluginsFeature::script_panel_key(const std::string& id, const SDL_KeyboardEvent& k) {
    ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return false;
    MapKey mk;
    if (map_key_of(k, &mk))
        for (size_t i = 0; i < p->keys.size(); ++i)
            if (p->keys[i].key == mk) {
                script_panel_call(id, 3 + static_cast<int>(i), p->sel);
                return true;
            }
    const u32 n = static_cast<u32>(p->rows.size());
    const u32 was = p->sel;
    switch (k.key) {
        case SDLK_UP: p->sel = step_row(*p, p->sel, -1); break;
        case SDLK_DOWN: p->sel = step_row(*p, p->sel, 1); break;
        case SDLK_HOME: p->sel = chosen_ok(*p, 0) ? 0 : step_row(*p, 0, 1); break;
        case SDLK_END: p->sel = n && chosen_ok(*p, n - 1) ? n - 1 : step_row(*p, n ? n - 1 : 0, -1); break;
        case SDLK_PAGEUP:
            for (u32 i = n ? std::max(1u, p->sel - top_for_last(*p, p->sel, p->body)) : 0; i-- > 0;) p->sel = step_row(*p, p->sel, -1);
            break;
        case SDLK_PAGEDOWN:
            for (u32 i = n ? rows_that_fit(*p, p->sel, p->body) : 0; i-- > 0;) p->sel = step_row(*p, p->sel, 1);
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (chosen_ok(*p, p->sel)) script_panel_call(id, 0, p->sel);
            return true;
        case SDLK_APPLICATION:
            if (chosen_ok(*p, p->sel)) script_panel_call(id, 2, p->sel);
            return true;
        default: return false;
    }
    ++script_ui()->panels_gen;
    status_.redraw();
    if (p->sel != was) script_panel_call(id, 1, p->sel);
    return true;
}

// Typed text while it has the keyboard: one of its keys (a character
// typed), or m for its menu.
bool PluginsFeature::script_panel_text(const std::string& id, std::string_view text) {
    ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return false;
    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(text.data()), text.size());
    if (!d.len || d.len != text.size()) return false;
    for (size_t i = 0; i < p->keys.size(); ++i) {
        const MapKey& key = p->keys[i].key;
        if (key.kind == MapKey::kChar && !(key.mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd)) && key.ch == d.cp) {
            script_panel_call(id, 3 + static_cast<int>(i), p->sel);
            return true;
        }
    }
    if (d.cp == 'm' && p->menu != LUA_NOREF && chosen_ok(*p, p->sel)) {
        script_panel_call(id, 2, p->sel);
        return true;
    }
    return false;
}

// A click on its cells (row and column of the side panel's grid): a row
// chosen; twice, opened; with the right button, its menu.
void PluginsFeature::script_panel_click(const std::string& id, int row, int col, const SDL_MouseButtonEvent& b) {
    (void)col;
    ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p || row < static_cast<int>(p->list_y) || static_cast<u32>(row) - p->list_y >= p->body) return;
    u32 i = p->top, line = static_cast<u32>(row) - p->list_y;
    while (i < p->rows.size() && line >= p->rows[i].lines()) line -= p->rows[i++].lines();
    script_panel_pick(id, i, b.button == SDL_BUTTON_RIGHT ? 2 : b.clicks >= 2 ? 1 : 0);
}

// A row clicked (in either side's view): how = 0 chosen, 1 opened (twice), 2 its menu.
void PluginsFeature::script_panel_pick(const std::string& id, u32 i, int how) {
    ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p || !chosen_ok(*p, i)) return;
    const bool moved = p->sel != i;
    p->sel = i;
    ++script_ui()->panels_gen;
    status_.redraw();
    if (moved) script_panel_call(id, 1, i);
    if (how == 1) script_panel_call(id, 0, i);
    else if (how == 2) script_panel_call(id, 2, i);
}

// ---------------------------------------------------------------- toolbar, status, menu

void PluginsFeature::script_toolbar_click(u32 i) {
    if (!script_ui() || !script_ui()->L || i >= script_ui()->toolbar.size()) return;
    const ScriptUi::ToolButton& b = script_ui()->toolbar[i];
    if (b.fn == LUA_NOREF || !b.enabled) return;
    lua_rawgeti(script_ui()->L, LUA_REGISTRYINDEX, b.fn);
    scripts_.script_call(0, 0, (b.id + ": toolbar").c_str());
    status_.redraw();
}

void PluginsFeature::script_status_click(const std::string& id) {
    if (!script_ui() || !script_ui()->L) return;
    for (const ScriptUi::StatusItem& it : script_ui()->status_items)
        if (it.id == id && it.fn != LUA_NOREF) {
            lua_rawgeti(script_ui()->L, LUA_REGISTRYINDEX, it.fn);
            scripts_.script_call(0, 0, (id + ": status").c_str());
            status_.redraw();
            return;
        }
}

// The toolbar's buttons of the plugins', for appstudio.cpp: icon, text, tip, ink, lit, enabled.
std::vector<ScriptButton> PluginsFeature::script_buttons() const {
    std::vector<ScriptButton> out;
    if (!script_ui()) return out;
    for (const ScriptUi::ToolButton& b : script_ui()->toolbar) out.push_back({b.icon, b.text, b.tip, b.ink, b.lit, b.enabled});
    return out;
}

// The status items of the plugins', for appstatus.cpp.
std::vector<ScriptStatus> PluginsFeature::script_status_items() const {
    std::vector<ScriptStatus> out;
    if (!script_ui()) return out;
    for (const ScriptUi::StatusItem& i : script_ui()->status_items) out.push_back({i.id, i.text, i.ink, i.style, i.left, i.priority, i.fn != LUA_NOREF});
    std::ranges::stable_sort(out, [](const ScriptStatus& a, const ScriptStatus& b) { return a.priority > b.priority; });
    return out;
}
u64 PluginsFeature::script_status_gen() const { return script_ui() ? script_ui()->status_gen : 0; }

// The command menu's keys of the plugins', for appleader.cpp: keys, label, and what they do.
std::vector<ScriptMenuKey> PluginsFeature::script_menu_keys() const {
    std::vector<ScriptMenuKey> out;
    if (!script_ui()) return out;
    for (const ScriptUi::MenuKey& m : script_ui()->menu_keys) out.push_back({m.keys, m.label, m.command, m.vim, m.group, m.fn != LUA_NOREF, m.where});
    return out;
}
u64 PluginsFeature::script_menu_gen() const { return script_ui() ? script_ui()->menu_gen : 0; }

void PluginsFeature::script_menu_run(const std::string& keys) {
    if (!script_ui() || !script_ui()->L) return;
    for (const ScriptUi::MenuKey& m : script_ui()->menu_keys)
        if (m.keys == keys && m.fn != LUA_NOREF) {
            lua_rawgeti(script_ui()->L, LUA_REGISTRYINDEX, m.fn);
            scripts_.script_call(0, 0, ("menu " + keys).c_str());
            status_.redraw();
            return;
        }
}

// ColorScheme, when the theme in use is another than the one last said.
void PluginsFeature::script_theme_seen() {
    if (!script_ui()) return;
    const std::string name = frame_.dark() ? workspace_.config().theme_dark : workspace_.config().theme_light;
    if (name == script_ui()->theme_seen) return;
    const bool first = script_ui()->theme_seen.empty();
    script_ui()->theme_seen = name;
    if (!first && script_ui()->L) scripts_.script_hook(kEvColorScheme, 0, {}, name);
}

// ---------------------------------------------------------------- the tests

namespace {
// "[plot: load, 100 points, 8 lines]", or why there is none.
std::string plot_dump(const ScriptUi::PanelRow& r, const std::string& why) {
    if (!r.plot_wrong.empty()) return "[no plot: " + r.plot_wrong + "]";
    if (!r.plot) return {};
    return "[plot: " + num_plot_said(*r.plot) + ", " + std::to_string(r.plot_lines) + " lines" + (why.empty() ? "" : ": " + why) + "]";
}
}  // namespace

std::string PluginsFeature::script_panel_dump(const std::string& id) {
    const ScriptUi::Panel* p = script_ui() ? script_ui()->panel(id) : nullptr;
    if (!p) return "no panel " + id;
    std::string out = p->id + (p->right ? " right" : " left") + (script_panel_shown(id) ? " shown" : " hidden") + " [" + p->title + "]";
    if (!p->badge.empty()) out += " badge=" + p->badge;
    if (!p->subtitle.empty()) out += " | " + p->subtitle;
    for (size_t i = 0; i < p->rows.size(); ++i) out += std::string(" | ") + (i == p->sel ? ">" : "") + (p->rows[i].heading ? "#" : "") + p->rows[i].text + (p->rows[i].detail.empty() ? "" : " (" + p->rows[i].detail + ")") + plot_dump(p->rows[i], plots_->why(id, static_cast<u32>(i)));
    return out;
}

std::string PluginsFeature::script_ui_dump() {
    if (!script_ui()) return "no scripts";
    const ScriptUi& s = *script_ui();
    std::string out = "panels:";
    for (const ScriptUi::Panel& p : s.panels)
        out += " " + p.id + (p.owner.empty() ? "" : "@" + p.owner) + "(" + (p.right ? "right" : "left") + (script_panel_shown(p.id) ? ",shown" : "") +
               (p.badge.empty() ? "" : ",badge=" + p.badge) + ")";
    out += " | toolbar:";
    for (const ScriptUi::ToolButton& b : s.toolbar) out += " " + b.id + (b.owner.empty() ? "" : "@" + b.owner);
    out += " | status:";
    for (const ScriptUi::StatusItem& i : s.status_items) out += " " + i.id + "=" + i.text;
    out += " | menu:";
    for (const ScriptUi::MenuKey& m : s.menu_keys) out += " " + m.keys + "=" + (m.group ? "+" : "") + m.label;
    if (!s.context_items.empty()) out += " | context:";
    for (const ScriptUi::ContextItem& c : s.context_items) out += " " + c.where + "/" + c.id + "=" + c.label;
    out += " | plugins:";
    for (const ScriptUi::PluginInfo& p : s.plugins) out += " " + p.name + (p.loaded ? "" : "(out)");
    return out;
}

// ---------------------------------------------------------------- completion and hover sources

bool PluginsFeature::script_sources(bool hover) const {
    if (!script_ui() || !script_ui()->L || script_ui()->sources.empty() || script_ui()->held) return false;
    const std::string lang = docs_.doc_language(*docs_.front_doc());
    return std::ranges::any_of(script_ui()->sources, [&](const ScriptUi::Source& x) { return x.hover == hover && (x.filetypes.empty() || std::ranges::find(x.filetypes, lang) != x.filetypes.end()); });
}

// Each source for the file in front called with what it is asked about and
// its `done`; what it gives back (or later to `done`) is shown.
static void ask_sources(ScriptUi& s, bool hover, u64 doc, u64 at, const std::string& lang, const std::function<void(lua_State*)>& push_ctx, const std::function<bool(int, int, const char*, const std::string&)>& call) {
    lua_State* L = s.L;
    std::vector<ScriptUi::Source> list;
    for (const ScriptUi::Source& x : s.sources)
        if (x.hover == hover && (x.filetypes.empty() || std::ranges::find(x.filetypes, lang) != x.filetypes.end())) list.push_back(x);
    for (const ScriptUi::Source& x : list) {
        if (s.L != L) return;
        auto push_done = [&] {
            lua_pushinteger(L, static_cast<lua_Integer>(doc));
            lua_pushinteger(L, static_cast<lua_Integer>(at));
            lua_pushlstring(L, x.id.data(), x.id.size());
            lua_pushcclosure(L, hover ? hover_done : complete_done, 3);
        };
        lua_rawgeti(L, LUA_REGISTRYINDEX, x.fn);
        push_ctx(L);
        push_done();
        if (!call(2, 1, ((hover ? "hover " : "complete ") + x.id).c_str(), x.id)) continue;
        if (lua_isnil(L, -1)) {  // (it answers later, if at all)
            lua_pop(L, 1);
            continue;
        }
        push_done();  // (what it gave, given to its done)
        lua_insert(L, -2);
        call(1, 0, ((hover ? "hover " : "complete ") + x.id).c_str(), x.id);
    }
}

void PluginsFeature::script_complete_ask(u64 anchor) {
    if (!script_sources(false)) return;
    const Doc& d = *docs_.front_doc();  // (not after the first is called: it may close it)
    const u64 doc = d.id;
    const u64 cur = d.ed.cursor(), line = d.ed.buf.line_of(cur), start = d.ed.buf.line_start(line);
    const std::string lang = docs_.doc_language(d), file = d.ed.path, word = d.ed.buf.text(anchor, cur - std::min(anchor, cur)), before = d.ed.buf.text(start, cur - start);
    auto push_ctx = [&](lua_State* L) {
        lua_createtable(L, 0, 7);
        lua_pushinteger(L, static_cast<lua_Integer>(doc));
        lua_setfield(L, -2, "buf");
        lua_pushlstring(L, file.data(), file.size());
        lua_setfield(L, -2, "file");
        lua_pushlstring(L, lang.data(), lang.size());
        lua_setfield(L, -2, "filetype");
        lua_pushinteger(L, static_cast<lua_Integer>(line + 1));
        lua_setfield(L, -2, "line");
        lua_pushinteger(L, static_cast<lua_Integer>(cur - start + 1));
        lua_setfield(L, -2, "col");
        lua_pushlstring(L, word.data(), word.size());
        lua_setfield(L, -2, "word");
        lua_pushlstring(L, before.data(), before.size());
        lua_setfield(L, -2, "before");
    };
    ask_sources(*script_ui(), false, doc, anchor, lang, push_ctx, [this](int n, int r, const char* w, const std::string& id) { return script_source_call(false, n, r, w, id); });
}

// A completion or hover source called: on the way of typing, so in the
// shorter time (script.input_timeout_ms); one that keeps failing is turned
// off (script_strike).
bool PluginsFeature::script_source_call(bool hover, int nargs, int nres, const char* what, const std::string& id) {
    const bool ok = scripts_.script_call(nargs, nres, what, workspace_.config().script_input_timeout_ms);
    if (!script_ui() || !script_ui()->L) return ok;
    ScriptUi& s = *script_ui();
    auto it = std::ranges::find_if(s.sources, [&](const ScriptUi::Source& x) { return x.hover == hover && x.id == id; });
    if (it != s.sources.end() && scripts_.script_strike(ok, it->fails, it->owner, (it->hover ? "its hover source " : "its completion source ") + id)) {
        it = std::ranges::find_if(s.sources, [&](const ScriptUi::Source& x) { return x.hover == hover && x.id == id; });
        if (it != s.sources.end()) {
            luaL_unref(s.L, LUA_REGISTRYINDEX, it->fn);
            s.sources.erase(it);
        }
    }
    return ok;
}

void PluginsFeature::script_hover_ask(u64 off, u64 w0, u64 w1, bool mouse) {
    if (!script_sources(true)) return;
    const Doc& d = *docs_.front_doc();  // (not after the first is called: it may close it)
    const u64 doc = d.id;
    const u64 line = d.ed.buf.line_of(off), start = d.ed.buf.line_start(line);
    const std::string lang = docs_.doc_language(d), file = d.ed.path, word = w1 > w0 ? d.ed.buf.text(w0, w1 - w0) : std::string();
    auto push_ctx = [&](lua_State* L) {
        lua_createtable(L, 0, 7);
        lua_pushinteger(L, static_cast<lua_Integer>(doc));
        lua_setfield(L, -2, "buf");
        lua_pushlstring(L, file.data(), file.size());
        lua_setfield(L, -2, "file");
        lua_pushlstring(L, lang.data(), lang.size());
        lua_setfield(L, -2, "filetype");
        lua_pushinteger(L, static_cast<lua_Integer>(line + 1));
        lua_setfield(L, -2, "line");
        lua_pushinteger(L, static_cast<lua_Integer>(off - start + 1));
        lua_setfield(L, -2, "col");
        lua_pushlstring(L, word.data(), word.size());
        lua_setfield(L, -2, "word");
        lua_pushboolean(L, mouse);
        lua_setfield(L, -2, "mouse");
    };
    ask_sources(*script_ui(), true, doc, off, lang, push_ctx, [this](int n, int r, const char* w, const std::string& id) { return script_source_call(true, n, r, w, id); });
}

// ---------------------------------------------------------------- documents

u64 PluginsFeature::script_doc_open(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus) {
    return layout_.doc_open_where(title, text, read_only, where, lang, focus);
}

// Its tab in front (the dock shown again, if it is there and hidden).
bool PluginsFeature::script_doc_show(u64 id, bool focus) { return layout_.doc_show_tab(id, focus); }

// ---------------------------------------------------------------- the file tree's

const ScriptTreeDeco* PluginsFeature::script_tree_deco(const std::string& path) const {
    if (!script_ui() || script_ui()->tree_decos.empty()) return nullptr;
    auto it = script_ui()->tree_decos.find(path);
    if (it == script_ui()->tree_decos.end())  // (one given from the tree's folder)
        if (const std::string root = layout_.panel_root_dir(); !root.empty() && path.size() > root.size() + 1 && path.starts_with(root) && path[root.size()] == '/')
            it = script_ui()->tree_decos.find(path.substr(root.size() + 1));
    return it == script_ui()->tree_decos.end() ? nullptr : &it->second;
}

u64 PluginsFeature::script_tree_gen() const { return script_ui() ? script_ui()->tree_gen : 0; }

// ---------------------------------------------------------------- right-click menus

struct PluginsFeature::ContextMenu {
    std::string where;  // whose ("editor", "tree"): blit.menu.context's names
    std::vector<ContextItem> items;
    std::vector<std::string> why;  // why each is where it is (empty: in the order they are written)
    bool saying = false;           // that shown in place of the keys ("?")
    u32 sel = 0;
    int x = 0, y = 0;  // where it was asked for (it is kept in the window)
    TextBox box;
    u64 drawn = ~0ull;  // what box was made for: the font and the item chosen
    SDL_Rect rect{};
};

void PluginsFeature::context_open(std::string where, int x, int y, std::vector<ContextItem> items) {
    // The likeliest first (editor.likeliest_first): the items between two
    // rules stay together, and the group with the best comes first.
    std::vector<ActionSeen> seen;
    std::vector<size_t> group, at;
    size_t groups = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        ContextItem& item = items[i];
        if (item.label.empty()) {
            ++groups;
            continue;
        }
        const std::string counted = where + ": " + (item.key.empty() ? item.label : item.key);
        seen.push_back({counted, item.fit, item.because, action_loses(item.label)});
        group.push_back(groups);
        at.push_back(i);
        if (item.run) item.run = [this, counted, run = std::move(item.run)] {
            input_.menu_picked(counted);
            run();
        };
    }
    std::vector<std::string> why;
    if (const std::vector<ActionPlace> places = input_.menu_places(seen); !places.empty()) {
        std::vector<ContextItem> ordered;
        size_t last = 0;
        for (const size_t i : action_order(places, group)) {
            if (!ordered.empty() && group[i] != last) ordered.push_back({}), why.emplace_back();
            last = group[i];
            ordered.push_back(std::move(items[at[i]]));
            why.push_back(places[i].why);
        }
        items = std::move(ordered);
    }
    // (No rule first, last, or two together.)
    std::vector<ContextItem> kept;
    for (ContextItem& i : items)
        if (!i.label.empty() || (!kept.empty() && !kept.back().label.empty())) kept.push_back(std::move(i));
    while (!kept.empty() && kept.back().label.empty()) kept.pop_back();
    status_.redraw();
    if (kept.empty()) return context_.reset();
    auto m = std::make_shared<ContextMenu>();
    m->where = std::move(where);
    m->items = std::move(kept);
    m->why = std::move(why);
    m->x = x;
    m->y = y;
    context_ = std::move(m);
}

void PluginsFeature::context_close(std::string_view where) {
    if (context_ && (where.empty() || context_->where == where)) context_.reset(), status_.redraw();
}

bool PluginsFeature::context_is(std::string_view where) const { return context_ && (where.empty() || context_->where == where); }

bool PluginsFeature::context_key(const SDL_KeyboardEvent& k) {
    if (!context_) return false;
    ContextMenu& m = *context_;
    const u32 n = static_cast<u32>(m.items.size());
    auto step = [&](u32 by) {  // (over the rules)
        for (u32 t = 0; t < n; ++t)
            if (!m.items[m.sel = (m.sel + by) % n].label.empty()) break;
    };
    context_text_ = true;  // (the text the key brings is not typed anywhere)
    switch (k.key) {
        case SDLK_LSHIFT: case SDLK_RSHIFT: case SDLK_LCTRL: case SDLK_RCTRL: case SDLK_LALT: case SDLK_RALT: case SDLK_LGUI: case SDLK_RGUI:
            context_text_ = false;
            return true;
        case SDLK_UP: case SDLK_K: step(n - 1); break;
        case SDLK_DOWN: case SDLK_J: case SDLK_TAB: step(1); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            std::function<void()> run = std::move(m.items[m.sel].run);
            context_close();
            if (run) run();
            return true;
        }
        case SDLK_QUESTION:
        case SDLK_SLASH:
            if (k.key == SDLK_QUESTION || (k.mod & SDL_KMOD_SHIFT)) {  // ("?": why each is where it is, in place of the keys)
                if (!m.why.empty()) m.saying = !m.saying, m.drawn = ~0ull;
                break;
            }
            [[fallthrough]];
        default: context_close(); return true;  // (Esc, or anything else: it goes)
    }
    status_.redraw();
    return true;
}

// The item of the menu a point of the window is on, or -1: also in the
// padding above the first (a division would take that for row 0) and on a
// line between groups.
int PluginsFeature::context_row(int wy) const {
    const ContextMenu& m = *context_;
    const int top = m.rect.y + frame_.look().pad_y;
    if (wy < top) return -1;
    const int row = (wy - top) / frame_.font().cell_h();
    return row < static_cast<int>(m.items.size()) && !m.items[static_cast<size_t>(row)].label.empty() ? row : -1;
}

bool PluginsFeature::context_mouse_down(const SDL_MouseButtonEvent& b) {
    if (!context_) return false;
    ContextMenu& m = *context_;
    const int wx = static_cast<int>(b.x * frame_.density()), wy = static_cast<int>(b.y * frame_.density());
    const bool inside = wx >= m.rect.x && wx < m.rect.x + m.rect.w && wy >= m.rect.y && wy < m.rect.y + m.rect.h;
    if (!inside) {
        context_close();
        return false;  // (the click is the rest's: a right click elsewhere opens another)
    }
    if (b.button == SDL_BUTTON_LEFT && frame_.font_ready()) {
        if (const int row = context_row(wy); row >= 0) {
            std::function<void()> run = std::move(m.items[static_cast<size_t>(row)].run);
            context_close();
            if (run) run();
        }
    }
    return true;
}

bool PluginsFeature::context_mouse_motion(const SDL_MouseMotionEvent& e) {
    if (!context_ || !frame_.font_ready()) return false;
    ContextMenu& m = *context_;
    const int wx = static_cast<int>(e.x * frame_.density()), wy = static_cast<int>(e.y * frame_.density());
    if (wx < m.rect.x || wx >= m.rect.x + m.rect.w || wy < m.rect.y || wy >= m.rect.y + m.rect.h) return false;
    if (const int row = context_row(wy); row >= 0 && static_cast<u32>(row) != m.sel) {
        m.sel = static_cast<u32>(row);
        status_.redraw();
    }
    return true;
}

// It goes over everything else, so it is added last.
void PluginsFeature::context_layout(int w, int h, FrameDesc& fd) {
    if (!context_ || !frame_.font_ready() || fd.popup_count >= std::size(fd.popups)) return;
    ContextMenu& m = *context_;
    Font& font = frame_.font();
    const Look l = frame_.look();
    const int cw = font.cell_w(), ch = font.cell_h();
    // What each item does, and on the right its key. The cells are made
    // again only when the item chosen or the font has changed.
    const u64 key = (static_cast<u64>(font.generation()) << 32) | m.sel;
    if (key != m.drawn) {
        m.drawn = key;
        u32 widest = 0, widest_key = 0;
        auto right = [&](size_t r) -> const std::string& { return m.saying && r < m.why.size() ? m.why[r] : m.items[r].keys; };
        for (size_t r = 0; r < m.items.size(); ++r) {
            widest = std::max(widest, width_of(m.items[r].label));
            widest_key = std::max(widest_key, width_of(right(r)));
        }
        const u32 cols = std::max<u32>(widest + (widest_key ? 3 + widest_key : 0), 8);
        const u32 rows = static_cast<u32>(m.items.size());
        m.box.resize(cols, rows);
        std::string rule;
        for (u32 c = 0; c < cols; ++c) rule += "\xE2\x94\x80";
        for (u32 r = 0; r < rows; ++r) {
            const ContextItem& i = m.items[r];
            if (i.label.empty()) {
                put(m.box, font, r, 0, rule, ink::kMuted);
                continue;
            }
            put(m.box, font, r, 0, i.label, ink::kText);
            if (const std::string& said = right(r); !said.empty()) put(m.box, font, r, cols - width_of(said), said, ink::kMuted);
            if (r == m.sel) m.box.select_row(r);
        }
    }
    Popup& p = fd.popups[fd.popup_count++];
    p.cols = m.box.cols;
    p.rows = m.box.rows;
    p.cells = m.box.cells.data();
    paint_sites(p, m.box);
    p.pad_x = l.edge;
    p.pad_y = l.pad_y;
    p.w = static_cast<int>(p.cols) * cw + 2 * p.pad_x;
    p.h = static_cast<int>(p.rows) * ch + 2 * p.pad_y;
    p.x = std::clamp(m.x, 0, std::max(0, w - p.w));
    p.y = std::clamp(m.y, 0, std::max(0, h - p.h));
    p.border_px = static_cast<float>(l.hair);
    p.ui = true;
    m.rect = {p.x, p.y, p.w, p.h};
    paint_ground(fd, PaintPart::kMenu, {p.x, p.y, p.x + p.w, p.y + p.h}, "context menu");
    for (int r = 0; r < static_cast<int>(m.items.size()); ++r)
        if (const ContextItem& i = m.items[static_cast<size_t>(r)]; !i.label.empty()) paint_hit(fd, PaintPart::kMenu, {p.x, p.y + p.pad_y + r * ch, p.x + p.w, p.y + p.pad_y + (r + 1) * ch}, "item", i.label);
    frame_.float_menu(p);
}

std::string PluginsFeature::context_dump(bool keys) const {
    if (!context_) return "no menu";
    std::string out = "menu " + context_->where + ":";
    for (size_t i = 0; i < context_->items.size(); ++i) {
        const ContextItem& it = context_->items[i];
        out += std::string(i ? " |" : "") + " " + (it.label.empty() ? std::string("-") : (i == context_->sel ? ">" : "") + it.label);
        if (context_->saying && i < context_->why.size() && !it.label.empty()) out += " (" + context_->why[i] + ")";
        if (keys && !it.keys.empty()) out += " (" + it.keys + ")";
    }
    return out;
}

bool PluginsFeature::context_pick(std::string_view label) {
    if (!context_) return false;
    for (ContextItem& i : context_->items)
        if (!i.label.empty() && i.label == label) {
            std::function<void()> run = std::move(i.run);
            context_close();
            if (run) run();
            return true;
        }
    return false;
}

// The editor's: where it was opened, the cursor goes (unless that is in what
// is selected), and what is done to the text there and the plugins' items.
void PluginsFeature::editor_context(float mx, float my) {
    Doc& d = *docs_.front_doc();
    if (d.drawn_over() || d.loading || d.sch) return;  // (text only: those have their own clicks)
    Editor& ed = d.ed;
    const u64 off = frame_.offset_at_point(mx, my);
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    const bool chosen = input_.vim_selected(&lo, &hi) || lo != hi;  // (Vim's Visual mode's, or the editor's own)
    if (!chosen || off < lo || off >= hi) ed.move_to(off, false), lo = hi = 0;
    std::vector<ContextItem> items;
    // (`because`: what makes it likely here, in words.)
    auto own = [&](std::string title, std::string because = {}) {
        if (!input_.command_exists(title)) return;
        const double fit = because.empty() ? 0 : kFitHere;
        items.push_back({title, input_.command_keys_shown(title), [this, title] { input_.command_by_title(title); }, {}, fit, std::move(because)});
    };
    // (What can be done here: a language server's only with one on the
    // file, the debugger's while it runs, git's on a line it changed.)
    const bool writable = !d.read_only && !d.vendor_locked();
    if (writable && hi > lo) own("Cut", "text is selected");
    if (hi > lo) own("Copy", "text is selected");
    if (writable) own("Paste");
    own("Select all");
    bool server_ready = false;
    if (code_.lsp_client().server_of(d.id, &server_ready) && server_ready) {
        items.push_back({});
        own("Show what this is");
        own("Go to the definition");
        own("Peek the definition");
        own("Find references");
        if (writable) {
            own("Rename the symbol\xE2\x80\xA6");
            const std::vector<Diagnostic>* found = code_.lsp_client().diagnostics_of(d.id);
            const u64 at_line = ed.buf.line_of(ed.cursor());
            const bool problem = found && std::ranges::any_of(*found, [&](const Diagnostic& x) { return x.start <= ed.buf.size() && ed.buf.line_of(x.start) == at_line; });
            own("Fixes and refactorings here (code actions)", problem ? "this line has a problem" : "");
            own("Format the file, or the selected lines");
        }
    }
    if (writable && !input_.comment_left().empty()) {  // (its comment syntax: the language's)
        if (items.empty() || !items.back().label.empty()) items.push_back({});
        own("Comment or uncomment the lines");
    }
    if (!ed.path.empty()) {
        items.push_back({});
        own("Add or remove a breakpoint");
        if (debug_.debug_running()) own("Run to the cursor", "the program is being debugged");
    }
    const u64 here = ed.buf.line_of(ed.cursor());
    if (std::ranges::any_of(d.hunks, [&](const GitHunk& h) {
            return (h.kind == GitHunk::kDeleted && h.line == here) || (h.kind != GitHunk::kDeleted && here >= h.line && here < u64(h.line) + h.count);
        })) {
        items.push_back({});
        own("Git: Stage the change at the cursor", "this line is changed");
        own("Git: Show the old text of the change at the cursor", "this line is changed");
        if (writable) own("Git: Revert the change at the cursor");
    }
    std::vector<ContextField> ctx = {{"buf", static_cast<i64>(d.id)}, {"file", ed.path}};
    const u64 at = ed.cursor(), line = ed.buf.line_of(at);
    ctx.push_back({"line", static_cast<i64>(line + 1)});
    ctx.push_back({"col", static_cast<i64>(at - ed.buf.line_start(line) + 1)});
    if (hi > lo) ctx.push_back({"selection", ed.buf.text(lo, std::min<u64>(hi - lo, 1 << 20))});
    std::vector<ContextItem> more = script_context("editor", std::move(ctx));
    if (!more.empty()) {
        items.push_back({});
        for (ContextItem& m : more) items.push_back(std::move(m));
    }
    context_open("editor", static_cast<int>(mx * frame_.density()), static_cast<int>(my * frame_.density()), std::move(items));
}

// The plugins' items for a menu: each whose `when(ctx)` is not false, its
// function called with ctx (or its command run).
std::vector<ContextItem> PluginsFeature::script_context(std::string_view where, std::vector<ContextField> ctx) {
    std::vector<ContextItem> out;
    if (!script_ui() || !script_ui()->L) return out;
    ScriptUi& s = *script_ui();
    lua_State* L = s.L;
    auto push_ctx = [L, where](const std::vector<ContextField>& fields) {
        lua_createtable(L, 0, static_cast<int>(fields.size()) + 1);
        lua_pushlstring(L, where.data(), where.size());
        lua_setfield(L, -2, "where");
        for (const auto& [k, v] : fields) {
            if (const std::string* str = std::get_if<std::string>(&v)) lua_pushlstring(L, str->data(), str->size());
            else if (const i64* n = std::get_if<i64>(&v)) lua_pushinteger(L, static_cast<lua_Integer>(*n));
            else lua_pushboolean(L, std::get<bool>(v));
            lua_setfield(L, -2, k.c_str());
        }
    };
    std::vector<ScriptUi::ContextItem> items;
    for (const ScriptUi::ContextItem& c : s.context_items)
        if (c.where == where) items.push_back(c);  // (a copy: `when` may change the list)
    for (const ScriptUi::ContextItem& c : items) {
        if (c.when != LUA_NOREF) {
            if (s.held) continue;  // (a script is stopped by the debugger: none can be asked)
            if (!script_ui() || script_ui()->L != L) return {};
            lua_rawgeti(L, LUA_REGISTRYINDEX, c.when);
            push_ctx(ctx);
            if (!scripts_.script_call(1, 1, ("menu " + c.id).c_str())) continue;
            const bool yes = lua_toboolean(L, -1) || lua_isnil(L, -1);
            lua_pop(L, 1);
            if (!yes) continue;
        }
        const std::string id = c.id, w(where);
        out.push_back({c.label, c.keys, [this, id, w, ctx, push_ctx, L] {
                           if (!script_ui() || script_ui()->L != L) return;
                           for (const ScriptUi::ContextItem& x : script_ui()->context_items)
                               if (x.where == w && x.id == id) {
                                   if (x.fn != LUA_NOREF) {
                                       lua_rawgeti(L, LUA_REGISTRYINDEX, x.fn);
                                       push_ctx(ctx);
                                       scripts_.script_call(1, 0, ("menu " + id).c_str());
                                   } else if (!x.command.empty() && !input_.command_by_title(x.command)) {
                                       status_.notify("No command \"" + x.command + "\"", kError);
                                   }
                                   status_.redraw();
                                   return;
                               }
                       }, "plugin item " + id});
    }
    return out;
}

}  // namespace blit

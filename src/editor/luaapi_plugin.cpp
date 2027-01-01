// blit.plugin: the plugins, loaded, reloaded and unloaded at run time.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appplugins.hpp"

namespace blit {

namespace {
struct PluginLua;
}  // namespace

template <>
struct ScriptApi::Area<PluginLua> : ScriptApi {
    // ------------------------------------------------ plugins, at run time
    static int plugin_list(lua_State* L) {
        const App::ScriptUi& s = ui(L);
        lua_createtable(L, static_cast<int>(s.plugins.size()), 0);
        lua_Integer i = 0;
        for (const ScriptUi::PluginInfo& p : s.plugins) {
            lua_createtable(L, 0, 4);
            lua_pushlstring(L, p.name.data(), p.name.size());
            lua_setfield(L, -2, "name");
            lua_pushlstring(L, p.dir.data(), p.dir.size());
            lua_setfield(L, -2, "dir");
            lua_pushboolean(L, p.loaded);
            lua_setfield(L, -2, "loaded");
            lua_pushboolean(L, p.by_path);
            lua_setfield(L, -2, "by_path");
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }

    // The plugin named, or (no name) the one calling.
    static std::string plugin_named(lua_State* L, int i, const char* what, bool* ok) {
        *ok = true;
        std::string name = is_str(L, i) ? std::string(str_at(L, i)) : plugin_of(L);
        if (name.empty()) {
            *ok = false;
            fail("%s: a plugin's name is wanted (this is not called from one)", what);
        }
        return name;
    }

    // blit.plugin.reload(name?): run again once the script running now is done
    static int plugin_reload(lua_State* L) {
        bool ok = false;
        const std::string name = plugin_named(L, 1, "blit.plugin.reload", &ok);
        if (!ok) return -1;
        lua_pushboolean(L, app(L).plugins().plugin_reload(name));
        return 1;
    }

    static int plugin_unload(lua_State* L) {
        bool ok = false;
        const std::string name = plugin_named(L, 1, "blit.plugin.unload", &ok);
        if (!ok) return -1;
        lua_pushboolean(L, app(L).plugins().plugin_unload(name));
        return 1;
    }

    // blit.plugin.load(name or folder, as?) -> its name, or nil and why
    static int plugin_load(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.plugin.load: a plugin's name or its folder is wanted");
        std::string err;
        const std::string what(str_at(L, 1));
        const std::string as = is_str(L, 2) ? std::string(str_at(L, 2)) : std::string();
        App::ScriptUi& s = ui(L);
        std::string by = std::exchange(s.setup_now, setting_setup(L));  // (loaded by a setup: it goes with it)
        const bool ok = app(L).plugins().plugin_load_named(what, as, &err);
        s.setup_now = std::move(by);
        if (!ok) {
            lua_pushnil(L);
            lua_pushlstring(L, err.data(), err.size());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    static int plugin_name(lua_State* L) {
        const std::string name = plugin_of(L);
        if (name.empty()) return 0;
        lua_pushlstring(L, name.data(), name.size());
        return 1;
    }

    static int plugin_dir(lua_State* L) {
        bool ok = false;
        const std::string name = plugin_named(L, 1, "blit.plugin.dir", &ok);
        if (!ok) return -1;
        const ScriptUi::PluginInfo* p = ui(L).plugin(name);
        if (!p) return 0;
        lua_pushlstring(L, p->dir.data(), p->dir.size());
        return 1;
    }

    // blit.plugin.state(defaults?) -> the calling plugin's table, kept across its reloads
    static int plugin_state(lua_State* L) {
        App::ScriptUi& s = ui(L);
        const std::string name = plugin_of(L);
        ScriptUi::PluginInfo* p = name.empty() ? nullptr : s.plugin(name);
        if (!p) return fail("blit.plugin.state: only a plugin has state kept across reloads");
        if (p->state == LUA_NOREF) {
            if (lua_istable(L, 1)) lua_pushvalue(L, 1);
            else lua_newtable(L);
            p->state = luaL_ref(L, LUA_REGISTRYINDEX);
        } else if (lua_istable(L, 1)) {  // (defaults for what it does not have yet: a field added since)
            lua_rawgeti(L, LUA_REGISTRYINDEX, p->state);
            lua_pushnil(L);
            while (lua_next(L, 1)) {
                lua_pushvalue(L, -2);
                if (lua_rawget(L, -4) == LUA_TNIL) {
                    lua_pop(L, 1);
                    lua_pushvalue(L, -2);
                    lua_insert(L, -2);
                    lua_rawset(L, -4);
                } else {
                    lua_pop(L, 2);
                }
            }
            lua_pop(L, 1);
        }
        lua_rawgeti(L, LUA_REGISTRYINDEX, p->state);
        return 1;
    }

    // blit.plugin.on_unload(fn): called before the plugin is taken out (unloaded, or run again)
    static int plugin_on_unload(lua_State* L) {
        if (!lua_isfunction(L, 1)) return fail("blit.plugin.on_unload: a function is wanted");
        App::ScriptUi& s = ui(L);
        const std::string name = plugin_of(L);
        ScriptUi::PluginInfo* p = name.empty() ? nullptr : s.plugin(name);
        if (!p) return fail("blit.plugin.on_unload: only a plugin is unloaded");
        lua_pushvalue(L, 1);
        p->on_unload.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
        return 0;
    }
};

namespace {
using Api = ScriptApi::Area<PluginLua>;
const luaL_Reg kPlugin[] = {{"list", api<Api::plugin_list>},     {"reload", api<Api::plugin_reload>}, {"unload", api<Api::plugin_unload>},
                            {"load", api<Api::plugin_load>},     {"name", api<Api::plugin_name>},     {"dir", api<Api::plugin_dir>},
                            {"state", api<Api::plugin_state>},   {"on_unload", api<Api::plugin_on_unload>},
                            {nullptr, nullptr}};

const LuaDocs kPluginDocs{
    "The plugins, and the one that is calling ([Reloading a plugin](plugins.md#reloading-a-plugin)).",
    {
        {"list", "fun(): { name: string, dir: string, loaded: boolean, by_path: boolean }[]",
         "Every plugin. `by_path` is one loaded from a folder of its own."},
        {"name", "fun(): string?",
         "The plugin that is calling; nil from init.lua."},
        {"dir", "fun(name?: string): string?",
         "A plugin's folder, the calling one's unless named."},
        {"load", "fun(what: string, as?: string): string|boolean|nil, string?",
         "Loads a plugin by its name or from its folder, or gives nil and why."},
        {"reload", "fun(name?: string): boolean",
         "Runs a plugin again (the calling one unless named), once the script running now is done."},
        {"unload", "fun(name?: string): boolean",
         "Takes a plugin out, with everything it added."},
        {"state", "fun(defaults?: table): table",
         "The calling plugin's table that is kept when it is run again."},
        {"on_unload", "fun(fn: fun())",
         "Calls a function before the plugin is taken out or run again."},
    }};
}  // namespace

BLIT_LUA(plugin, 1100, kPlugin, kPluginDocs)

}  // namespace blit

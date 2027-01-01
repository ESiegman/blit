// The functions scripts call, as the files of blit's Lua API share them
// (src/editor/luaapi*.cpp): ScriptApi, the helpers their functions use,
// api<F>, and how each area adds its table to `blit` (LuaTable, BLIT_LUA).
//
// Each area's functions are in a file of its own, luaapi_AREA.cpp, as an
// explicit specialization of ScriptApi::Area (a member of ScriptApi, a
// friend of App's: they reach App as ScriptApi does), with its table at
// the end of the file:
//
//     namespace { struct GitLua; }
//     template <> struct ScriptApi::Area<GitLua> : ScriptApi {
//         static int git_on(lua_State* L) { ... }
//     };
//     namespace {
//     using Api = ScriptApi::Area<GitLua>;
//     const luaL_Reg kGit[] = {{"on", api<Api::git_on>}, {nullptr, nullptr}};
//     const LuaDocs kGitDocs{"What the Git tab knows.", {{"on", "fun(fn: fun()): integer", "Calls ..."}}};
//     }
//     BLIT_LUA(git, 2400, kGit, kGitDocs)
//
// The table `blit` (open_api, luaapi.cpp) has its own functions (kTop) and,
// in the order of their numbers (then their names), every area's table as
// blit.NAME. lua_meta_text lists them the same way.
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <unistd.h>

#include <cstdlib>

#include "applua.hpp"
#include "hwtools.hpp"
#include "json.hpp"
#include "wake.hpp"

namespace blit {

// Calls F, and raises the error it found (once F's variables are gone),
// with the place in the script that called: the first Lua on the stack.
// While F runs, script::g_in_api counts it: Lua is never refused memory
// then (the error would jump over F's C++), only the count hook checks.
template <int (*F)(lua_State*)>
int api(lua_State* L) {
    int n;
    {
        struct In {
            In() { ++script::g_in_api; }
            ~In() { --script::g_in_api; }
        } in;
        n = F(L);
    }
    if (n >= 0) return n;
    lua_Debug ar;
    for (int level = 1; lua_getstack(L, level, &ar); ++level) {
        lua_getinfo(L, "Sl", &ar);
        if (ar.currentline > 0) {
            lua_pushfstring(L, "%s:%d: %s", ar.short_src, ar.currentline, script::g_err);
            return lua_error(L);
        }
    }
    lua_pushstring(L, script::g_err);
    return lua_error(L);
}

// The functions Lua calls. What is here is what more than one area's file
// uses; each area's own are in its ScriptApi::Area.
struct ScriptApi {
    template <class Tag>
    struct Area;  // an area's functions (luaapi_*.cpp)

    // Two of luaapi.cpp's own that other areas' functions call too (defined there).
    static int on_events(lua_State* L);  // blit.on (blit.git.on is one)
    static int opt_put(lua_State* L, const std::string& key, int value, const std::string& where);  // a setting set as blit.opt sets it (blit.theme's)

    static int plot(lua_State* L);  // blit.plot (luaapi_buffer.cpp)
    static void push_test_ui(lua_State* L);  // `ui` in the tests of --lua-test (luaapi_test.cpp)

    static App& app(lua_State* L) { return *app_of(L); }

    // Whether a script may write to this path: anything but hardware (a
    // device, /dev/ttyUSB0, hwtools.hpp), and that too while the user has
    // armed hardware for scripts (App::hardware_armed says so if not).
    static bool hardware_write_ok(lua_State* L, const std::string& path) {
        std::string full = path;
        if (!full.starts_with('/')) {
            char here[4096];
            if (::getcwd(here, sizeof here)) full = std::string(here) + "/" + full;
        }
        bool hw = hardware_path(full);
        if (!hw) {  // (a link to a device)
            char real[4096];
            if (::realpath(full.c_str(), real)) hw = hardware_path(real);
        }
        return !hw || app(L).hardware_armed("write to " + path);
    }

    static App::ScriptUi& ui(lua_State* L) { return *app_of(L)->script_; }

    // The plugin whose call this is: the one the first file of Lua on the
    // stack is from ("" for init.lua and the user's own files, a project's,
    // and for :lua). What a plugin keeps (its store, secrets, state) is by
    // this; what it registers, by owner().
    static std::string plugin_of(lua_State* L) {
        App::ScriptUi& s = ui(L);
        if (s.plugins.empty()) return {};
        const auto task = [&](lua_State* co) {
            const auto it = s.tasks.find(co);
            return it == s.tasks.end() || ScriptUi::is_setup(it->second) ? std::string() : it->second;
        };
        if (s.acting) return task(s.acting);  // (what a task waits for is the task's: it ends with it)
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "S", &ar);
            if (ar.source && ar.source[0] == '@') return s.owner_of_source(ar.source);
        }
        if (s.task) return task(s.task);  // (a task's last call, whose own frame has gone: return blit.system(...))
        return s.called.starts_with('@') ? s.owner_of_source(s.called.c_str()) : std::string();
    }

    // Whose what this call registers is: a setup's (ScriptUi::Setup: a
    // project's file, a machine's, a temporary session), whichever file's
    // function does it for it; else the plugin's; "" for init.lua and the
    // user's own. The functions a setup gives blit are marked its own
    // (setup_marks), so what they register later is too.
    static std::string owner(lua_State* L) {
        App::ScriptUi& s = ui(L);
        if (s.plugins.empty() && s.setups.empty() && s.setup_now.empty()) return {};
        std::string who = owner_asked(L);
        if (ScriptUi::is_setup(who)) {
            if (!s.setup(who)) s.strays.insert(who);
            setup_marks(L, who);
        }
        return who;
    }
    static std::string owner_asked(lua_State* L) {
        App::ScriptUi& s = ui(L);
        const auto task = [&](lua_State* co) {
            const auto it = s.tasks.find(co);
            return it == s.tasks.end() ? std::string() : it->second;
        };
        if (s.acting) return task(s.acting);
        if (s.task)
            if (std::string who = task(s.task); ScriptUi::is_setup(who)) return who;
        if (!s.setup_now.empty()) return s.setup_now;
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "S", &ar);
            if (!ar.source || ar.source[0] != '@') continue;
            std::string who = s.owner_of_source(ar.source);
            return who.empty() ? s.setup_of_source(ar.source) : who;
        }
        if (s.task) return task(s.task);
        std::string who = s.owner_of_source(s.called);
        return who.empty() ? s.setup_of_source(s.called) : who;
    }
    // (luaapi_setup.cpp) The functions among the call's arguments, and in
    // the tables of options among them, marked the setup's.
    static void setup_marks(lua_State* L, const std::string& who);
    // Whose the function at `i` is, as marked or by the file it is from: a setup's name, or "".
    static std::string setup_of_fn(lua_State* L, int i);

    // The setup a setting made here is in the layer of: the caller, or the one that loaded the plugin it is ("" none).
    static std::string setting_setup(lua_State* L) {
        const std::string by = owner(L);
        if (ScriptUi::is_setup(by)) return by;
        const ScriptUi::PluginInfo* p = ui(L).plugin(by);
        return p ? p->by : std::string();
    }

    // The caller, as the lists of what scripts register take it (scriptsetup.hpp).
    static SetupWho who(lua_State* L) {
        const std::string by = owner(L);
        return ui(L).who(by, ScriptUi::is_setup(by) ? plugin_of(L) : std::string());
    }
    static Keymaps::Who map_who(lua_State* L) {
        const std::string by = owner(L);
        return ui(L).map_who(by, ScriptUi::is_setup(by) ? plugin_of(L) : std::string());
    }

    // What the setups do as the window goes on (src/app/appsetups.cpp).
    static void setups_machine(App& a);                                   // this machine's own file run (init.lua has just been)
    static void setups_follow(App& a, const std::string& dir, bool again = false);  // the working folder is `dir`: the last one's out, its own in (again: also where they are in effect)
    static void setups_tick(App& a);                                      // what waited for the script running to end
    static bool setups_waiting(const ScriptUi& s);                        // whether anything does
    static bool setups_saved(App& a, const std::string& path);            // a file saved in blit: one of theirs (run again)?
    static void setups_again(App& a, bool machine);                       // the machine's run again, or the folder's
    static void setups_folder_out(App& a);                                // the folder's taken out
    static bool call(App& a, int nargs, int nres, const char* what);      // App::script_call
    static void machine_open(App& a);                                     // the machine's own file, made if it is not there, opened
    static void setups_disk(App& a);                                      // theirs changed on disk: run again
    static void setups_apply(App& a);                                     // settings, profiles and blit.keys that came or went: in effect
    static bool setup_run(App& a, ScriptUi::Setup::Kind kind, const std::string& path, std::string name);
    static void setup_leave(App& a, const std::string& name);
    static std::vector<const std::vector<ConfigSetting>*> settings_layers(const App& a);  // every layer of the settings, the lowest first (applua.cpp)
    static void session_start(App& a);
    static void session_end(App& a);
    static std::string setups_said(App& a);  // what each set up, and what that is over
    static std::string machine_file(App& a, const std::string& host);  // machines/HOST.lua beside init.lua ("" host: this machine), whether or not it is there

    // The project whose own .blit/init.lua, or a file that one loaded, the call is from: its folder, or "".
    static std::string project_of(lua_State* L) {
        App::ScriptUi& s = ui(L);
        const auto task = [&](lua_State* co) {
            const auto it = s.task_projects.find(co);
            return it == s.task_projects.end() ? std::string() : it->second;
        };
        if (s.acting) return task(s.acting);
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "S", &ar);
            if (ar.source && ar.source[0] == '@') return s.project_of_source(ar.source);
        }
        return s.task ? task(s.task) : s.project_of_source(s.called);
    }

    // Where the call is written: the first file of Lua on the stack and its
    // line, "init.lua:12" ("" for :lua's).
    static std::string place(lua_State* L) {
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "Sl", &ar);
            if (ar.source && ar.source[0] == '@') return std::string(ar.source + 1) + ":" + std::to_string(ar.currentline);
        }
        return {};
    }

    // The document a script means: a number, or nil or 0 for the one in front.
    static Doc* doc_at(lua_State* L, int i) {
        App& a = app(L);
        i64 id = 0;
        if (!lua_isnoneornil(L, i) && !int_at(L, i, &id)) return nullptr;
        if (id == 0) return a.pane_->doc;
        return a.find_doc(static_cast<u64>(id));
    }

    // How many lines the text has as Vim counts them: one that ends in a line break has no empty line after it.
    static i64 text_lines(const Editor& ed) {
        const u64 n = ed.buf.line_count();
        return static_cast<i64>(n > 1 && ed.buf.line_start(n - 1) == ed.buf.size() ? n - 1 : n);
    }

    // A line number of a script's (from 1; negative from the end, -1 the last) as one from 0.
    static bool line_at(i64 count, i64 n, bool past_end, u64* out) {
        if (n < 0) n = count + 1 + n;
        if (n < 1 || n > count + (past_end ? 1 : 0)) return false;
        *out = static_cast<u64>(n - 1);
        return true;
    }

    // Before the window is up (init.lua): what needs it is done once it is.
    static int later(lua_State* L, char what) {
        ui(L).later.emplace_back(what, std::string(str_at(L, 1)));
        return 0;
    }

    // The programs run in the background for scripts, made when first asked for.
    static Jobs& programs(lua_State* L) {
        App::ScriptUi& s = ui(L);
        if (!s.jobs) {
            s.jobs = std::make_unique<Jobs>();
            s.jobs->set_notify([] { post_wake(Wake::kScript); });
            if (!app(L).env_settled_) s.jobs->hold();  // (init.lua's: started once blit's environment is set)
        }
        return *s.jobs;
    }

    // ------------------------------------------------ panels, toolbar, status, menu (appplugin.cpp draws them)
    // A function field of a table, taken (its old one let go): false takes it away.
    static void take_fn(lua_State* L, int t, const char* name, App::ScriptUi& s, int* ref) {
        const int type = field(L, t, name);
        if (type == LUA_TFUNCTION) {
            s.unref(*ref);
            *ref = luaL_ref(L, LUA_REGISTRYINDEX);
            return;
        }
        if (type == LUA_TBOOLEAN && !lua_toboolean(L, -1)) s.unref(*ref);
        lua_pop(L, 1);
    }

    // A string field (or a number, as text), when it is there.
    static bool take_str(lua_State* L, int t, const char* name, std::string* out) {
        const int type = field(L, t, name);
        const bool there = type == LUA_TSTRING || type == LUA_TNUMBER;
        if (there) *out = std::string(str_at(L, -1));
        else if (type == LUA_TBOOLEAN && !lua_toboolean(L, -1)) out->clear();
        lua_pop(L, 1);
        return there;
    }

    // ------------------------------------------------ what goes on beside them (files watched, connections, devices)
    static constexpr size_t kMostLives = 256;  // how many the scripts may hold at once: each has a thread
    static int live_add(lua_State* L, std::unique_ptr<ScriptLive> it, int fn, const char* what) {
        App::ScriptUi& s = ui(L);
        ScriptUi::Live l;
        l.id = s.next_live++;
        l.it = std::move(it);
        lua_pushvalue(L, fn);
        l.fn = luaL_ref(L, LUA_REGISTRYINDEX);
        l.owner = owner(L);
        l.what = what;
        l.asked = app(L).user_asked_;
        lua_pushinteger(L, static_cast<lua_Integer>(l.id));
        s.lives.push_back(std::move(l));
        return 1;
    }
    static bool live_room(lua_State* L) {
        size_t n = 0;
        for (const ScriptUi::Live& l : ui(L).lives) n += !l.stopped;
        return n < kMostLives;
    }
    template <class T>
    static T* live_at(lua_State* L, int i) {
        i64 id = 0;
        if (int_at(L, i, &id))
            for (const ScriptUi::Live& l : ui(L).lives)
                if (l.id == static_cast<u64>(id) && !l.stopped && l.what == T::kWhat) return static_cast<T*>(l.it.get());
        return nullptr;
    }
    // (Only marked: this may be called from inside its own news, or by the collector.)
    static int live_stop(lua_State* L) {
        i64 id = 0;
        if (int_at(L, 1, &id))
            for (ScriptUi::Live& l : ui(L).lives)
                if (l.id == static_cast<u64>(id)) l.stopped = true;
        return 0;
    }

    // ------------------------------------------------ git, language servers, problems (read, and fed)
    // JSON, from a Lua value (a table with 1..n is an array, one with other
    // keys an object, an empty one an object unless it has json_list's mark;
    // nil and json_null null). False for what JSON cannot hold: a function, a
    // table with both kinds of keys or with holes, a number that is not finite.
    static bool json_of(lua_State* L, int i, std::string& out, int depth = 0) {
        i = lua_absindex(L, i);
        switch (lua_type(L, i)) {
            case LUA_TNIL: out += "null"; return true;
            case LUA_TBOOLEAN: out += lua_toboolean(L, i) ? "true" : "false"; return true;
            case LUA_TNUMBER: {
                char b[40];
                if (!lua_isinteger(L, i) && !std::isfinite(lua_tonumber(L, i))) return false;
                if (lua_isinteger(L, i)) std::snprintf(b, sizeof b, "%lld", static_cast<long long>(lua_tointeger(L, i)));
                else std::snprintf(b, sizeof b, "%.17g", static_cast<double>(lua_tonumber(L, i)));
                out += b;
                return true;
            }
            case LUA_TSTRING: json::quote(out, str_at(L, i)); return true;
            case LUA_TTABLE: break;
            case LUA_TLIGHTUSERDATA:
                if (lua_touserdata(L, i)) return false;
                out += "null";
                return true;
            default: return false;
        }
        if (depth > 32 || !lua_checkstack(L, 4)) return false;
        const int top = lua_gettop(L);
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, i));
        if (n > 0) {
            for (lua_pushnil(L); lua_next(L, i);) {  // (a key that is none of 1..n would be lost)
                lua_pop(L, 1);
                if (lua_isinteger(L, -1) && lua_tointeger(L, -1) >= 1 && lua_tointeger(L, -1) <= n) continue;
                lua_pop(L, 1);
                return false;
            }
            out += '[';
            for (lua_Integer k = 1; k <= n; ++k) {
                if (k > 1) out += ',';
                lua_rawgeti(L, i, k);
                const bool ok = json_of(L, -1, out, depth + 1);
                lua_pop(L, 1);
                if (!ok) return false;
            }
            out += ']';
            return true;
        }
        lua_pushnil(L);
        if (!lua_next(L, i) && json_listed(L, i)) return out += "[]", true;
        lua_settop(L, top);
        out += '{';
        bool first = true;
        lua_pushnil(L);
        while (lua_next(L, i)) {
            if (lua_type(L, -2) != LUA_TSTRING) {
                lua_pop(L, 2);
                return false;
            }
            if (!first) out += ',';
            first = false;
            json::quote(out, str_at(L, -2));
            out += ':';
            if (!json_of(L, -1, out, depth + 1)) {
                lua_pop(L, 2);
                return false;
            }
            lua_pop(L, 1);
        }
        out += '}';
        return true;
    }

    // Null where a table has to keep it (blit.json.null).
    static void json_null(lua_State* L) { lua_pushlightuserdata(L, nullptr); }
    // The table on top marked as a list, so that an empty one is written [] (blit.json.array).
    static void json_list(lua_State* L) {
        luaL_newmetatable(L, kJsonList);
        lua_setmetatable(L, -2);
    }
    static bool json_listed(lua_State* L, int i) {
        if (!lua_getmetatable(L, i)) return false;
        luaL_getmetatable(L, kJsonList);
        const bool same = lua_rawequal(L, -1, -2);
        lua_pop(L, 2);
        return same;
    }
    static constexpr const char* kJsonList = "blit.json.array";

    // And a JSON value as Lua's (null: nil), on the stack. `back`: to be
    // written again as it was: its lists marked (json_list); with `nulls`, its
    // nulls kept (json_null).
    static void push_json(lua_State* L, json::Value v, int depth = 0, bool back = false, bool nulls = false) {
        if (depth > 64 || !lua_checkstack(L, 4)) return lua_pushnil(L);
        switch (v.type()) {
            case json::Type::Bool: lua_pushboolean(L, v.boolean()); return;
            case json::Type::Number: {
                const std::string_view as = v.number_text();  // (a whole one with every digit: an id of 64 bits)
                i64 whole = 0;
                if (const auto [end, bad] = std::from_chars(as.data(), as.data() + as.size(), whole); bad == std::errc() && end == as.data() + as.size())
                    return lua_pushinteger(L, static_cast<lua_Integer>(whole));
                const double d = v.number();
                if (d == std::floor(d) && std::fabs(d) < 9.0e15) lua_pushinteger(L, static_cast<lua_Integer>(d));
                else lua_pushnumber(L, d);
                return;
            }
            case json::Type::String: lua_pushlstring(L, v.str().data(), v.str().size()); return;
            case json::Type::Array: {
                lua_createtable(L, static_cast<int>(std::min<size_t>(v.size(), 1u << 16)), 0);
                lua_Integer k = 0;
                for (json::Value e : v) {
                    push_json(L, e, depth + 1, back, nulls);
                    lua_rawseti(L, -2, ++k);
                }
                if (back) json_list(L);
                return;
            }
            case json::Type::Object: {
                lua_createtable(L, 0, static_cast<int>(std::min<size_t>(v.size(), 1u << 16)));
                for (json::Value m : v) {
                    lua_pushlstring(L, m.key().data(), m.key().size());
                    push_json(L, m, depth + 1, back, nulls);
                    lua_rawset(L, -3);
                }
                return;
            }
            default: nulls ? json_null(L) : lua_pushnil(L); return;
        }
    }
};

namespace script {
extern const char* const kAsyncLua;  // blit.async's tasks, in Lua (luaapi_async.cpp)
extern const char* const kSetupLua;  // what a setup's file changes of Lua's own tables (luaapi_setup.cpp)
extern const char* const kStoreLua;  // blit.db.transaction (luaapi_store.cpp)
extern const char* const kPipeLua;   // blit.pipe (luaapi_pipe.cpp)
extern const char* const kHardwareLua;  // blit.hardware (luaapi_hardware.cpp)
extern const char* const kWavesLua;  // blit.waves (luaapi_waves.cpp)
void open_buffers(lua_State* L);     // what buffers can do, before the first is made (luaapi_buffer.cpp)
}

// What a function of the API is, for docs/lua.md (docs/generate.py) and for
// lua-language-server: its name, its type as lua-language-server writes one,
// and what it does, in Markdown (a link's address is as from docs/). A name
// of "" is the table itself called, blit.async(fn). A test fails for a
// function that has none.
struct LuaDoc {
    const char* name;
    const char* type;
    const char* about;
};
// And of an area's table: what it is for, its functions (those written in
// Lua too), and the types they take and give ("---@class", as
// lua-language-server reads them; a method says what it does after its type).
struct LuaDocs {
    const char* about;
    std::vector<LuaDoc> list;
    const char* types = "";
};

// An area's table of functions, as blit.NAME (BLIT_LUA): its number, its
// name, its functions, and what they are.
struct LuaTable {
    int order;
    const char* name;
    const luaL_Reg* funcs;
    const LuaDocs* docs;
    static std::vector<LuaTable>& all() {
        static std::vector<LuaTable> list;  // (a function's own: made when first asked for, whatever file asks first)
        return list;
    }
    // In the order they are put into `blit`: by their numbers, then their names.
    static std::vector<LuaTable> sorted() {
        std::vector<LuaTable> list = all();
        std::ranges::stable_sort(list, [](const LuaTable& a, const LuaTable& b) { return a.order != b.order ? a.order < b.order : std::string_view(a.name) < b.name; });
        return list;
    }
};

// What blit's own functions and values are (those in no area's table).
const LuaDocs& lua_top_docs();

struct LuaTableReg {
    LuaTableReg(int order, const char* name, const luaL_Reg* funcs, const LuaDocs* docs) { LuaTable::all().push_back({order, name, funcs, docs}); }
};

// An area's table: BLIT_LUA(name, order, funcs, docs), at the end of its file
// (and in namespace blit), funcs ending in {nullptr, nullptr}. The order places it
// among the others (100 to 2600 today, spaced so that one can go between).
#define BLIT_LUA(name, order, funcs, docs) \
    namespace {                      \
    const LuaTableReg name##_lua{order, #name, funcs, &docs}; \
    }

}  // namespace blit


#pragma once
// What the scripting's code shares (src/app/applua.cpp runs the scripts,
// src/editor/luaapi.cpp is what they can call, and appplugin.cpp, appinstance.cpp,
// appemb.cpp and appdebugview.cpp read Lua values): Lua's
// headers and small helpers over them. The state and the events, which the
// rest of App uses too, are in src/editor/scripthooks.hpp, which has no Lua.
#include <dirent.h>
#include <sys/stat.h>

#include <lua.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include "remote.hpp"
#include "app.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "buildmatch.hpp"
#include "finder.hpp"
#include "job.hpp"
#include "keymap.hpp"
#include "project.hpp"
#include "tests.hpp"
#include "textbox.hpp"
#include "scripthooks.hpp"
#include "utf8.hpp"

namespace blit {

// (Helpers of these two files alone: in a namespace of their own, so that
// each file may use some of them and not others.)
namespace script {

static_assert(kNoRef == LUA_NOREF);
// What went wrong in the function Lua called, for api<>() to raise once
// that function has returned.
inline char g_err[1024];
[[gnu::format(printf, 1, 2)]] inline int fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(g_err, sizeof g_err, fmt, ap);
    va_end(ap);
    return -1;
}

inline bool is_str(lua_State* L, int i) { return lua_type(L, i) == LUA_TSTRING; }
inline std::string_view str_at(lua_State* L, int i) {
    size_t n = 0;
    const char* s = lua_tolstring(L, i, &n);
    return s ? std::string_view(s, n) : std::string_view();
}
inline bool int_at(lua_State* L, int i, i64* out) {
    int ok = 0;
    const lua_Integer v = lua_tointegerx(L, i, &ok);
    if (ok) *out = static_cast<i64>(v);
    return ok;
}
inline bool opt_int(lua_State* L, int i, i64 def, i64* out) {
    if (lua_isnoneornil(L, i)) {
        *out = def;
        return true;
    }
    return int_at(L, i, out);
}
// A field of a table, without its metamethods (which could raise errors):
// pushes it and returns its type.
inline int field(lua_State* L, int t, const char* name) {
    t = lua_absindex(L, t);
    if (!lua_istable(L, t)) {
        lua_pushnil(L);
        return LUA_TNIL;
    }
    lua_pushstring(L, name);
    return lua_rawget(L, t);
}
inline std::string field_str(lua_State* L, int t, const char* name, std::string def = {}) {
    if (field(L, t, name) == LUA_TSTRING) def = std::string(str_at(L, -1));
    lua_pop(L, 1);
    return def;
}
inline i64 field_int(lua_State* L, int t, const char* name, i64 def) {
    if (field(L, t, name) == LUA_TNUMBER) int_at(L, -1, &def);
    lua_pop(L, 1);
    return def;
}
inline bool field_bool(lua_State* L, int t, const char* name, bool def) {
    if (field(L, t, name) == LUA_TBOOLEAN) def = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return def;
}
// The strings of an array (other values are turned into strings as tostring would not: they are left out).
inline std::vector<std::string> strings_at(lua_State* L, int t) {
    std::vector<std::string> out;
    if (!lua_istable(L, t)) return out;
    t = lua_absindex(L, t);
    const lua_Unsigned n = lua_rawlen(L, t);
    for (lua_Unsigned i = 1; i <= n; ++i) {
        const int type = lua_rawgeti(L, t, static_cast<lua_Integer>(i));
        if (type == LUA_TSTRING || type == LUA_TNUMBER) out.emplace_back(str_at(L, -1));
        lua_pop(L, 1);
    }
    return out;
}
// Tasks from a list: {name =, cmd =, cwd =, default =, problems =} each, or a command alone.
inline std::vector<BuildTask> tasks_at(lua_State* L, int t, const std::string& system) {
    std::vector<BuildTask> out;
    if (!lua_istable(L, t)) return out;
    t = lua_absindex(L, t);
    const lua_Unsigned n = lua_rawlen(L, t);
    for (lua_Unsigned i = 1; i <= n; ++i) {
        const int type = lua_rawgeti(L, t, static_cast<lua_Integer>(i));
        BuildTask task;
        task.system = system;
        if (type == LUA_TSTRING) {
            task.name = task.cmd = std::string(str_at(L, -1));
        } else if (type == LUA_TTABLE) {
            task.cmd = field_str(L, -1, "cmd");
            task.name = field_str(L, -1, "name", task.cmd);
            task.cwd = field_str(L, -1, "cwd");
            task.def = field_bool(L, -1, "default", false);
            if (field(L, -1, "problems") == LUA_TSTRING) task.problems.emplace_back(str_at(L, -1));  // ("none")
            else task.problems = strings_at(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (!task.cmd.empty()) out.push_back(std::move(task));
    }
    return out;
}

// A Lua value as TOML writes it, for a setting: true, 14, "text", ["a", "b"].
inline bool toml_of(lua_State* L, int i, std::string* out) {
    switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: *out = lua_toboolean(L, i) ? "true" : "false"; return true;
        case LUA_TNUMBER: {
            char buf[64];
            if (lua_isinteger(L, i)) std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(lua_tointeger(L, i)));
            else std::snprintf(buf, sizeof buf, "%.17g", lua_tonumber(L, i));
            *out = buf;
            return true;
        }
        case LUA_TSTRING: *out = toml_quote(str_at(L, i)); return true;
        case LUA_TTABLE: {
            *out = "[";
            const lua_Unsigned n = lua_rawlen(L, i);
            for (lua_Unsigned k = 1; k <= n; ++k) {
                const int t = lua_rawgeti(L, i, static_cast<lua_Integer>(k));
                const bool ok = t == LUA_TSTRING;
                if (ok) *out += (k > 1 ? ", " : "") + toml_quote(str_at(L, -1));
                lua_pop(L, 1);
                if (!ok) return false;
            }
            *out += "]";
            return true;
        }
        default: return false;
    }
}

inline void push_value(lua_State* L, const ConfigValue& v) {
    switch (v.kind) {
        case ConfigValue::kBool: lua_pushboolean(L, v.flag); break;
        case ConfigValue::kNumber:
            if (v.number == std::floor(v.number) && std::fabs(v.number) < 9e15) lua_pushinteger(L, static_cast<lua_Integer>(v.number));
            else lua_pushnumber(L, v.number);
            break;
        case ConfigValue::kText: lua_pushlstring(L, v.text.data(), v.text.size()); break;
        case ConfigValue::kList:
            lua_createtable(L, static_cast<int>(v.list.size()), 0);
            for (size_t k = 0; k < v.list.size(); ++k) {
                lua_pushlstring(L, v.list[k].data(), v.list[k].size());
                lua_rawseti(L, -2, static_cast<lua_Integer>(k + 1));
            }
            break;
        default: lua_pushnil(L); break;
    }
}

// Vim's short names for a few settings, for :set.
const struct {
    const char* vim;
    const char* key;
} kVimNames[] = {{"ts", "editor.tab_width"},      {"tabstop", "editor.tab_width"},     {"sw", "editor.indent_width"},
                 {"shiftwidth", "editor.indent_width"}, {"so", "editor.scrolloff"}, {"scrolloff", "editor.scrolloff"}, {"nu", "editor.line_numbers"}, {"number", "editor.line_numbers"},
                 {"rnu", "editor.relative_numbers"}, {"relativenumber", "editor.relative_numbers"},
                 {"tm", "keys.timeout_ms"},       {"timeoutlen", "keys.timeout_ms"},   {"guifont", "font.family"},
                 {"mapleader", "keys.leader"},    {"modal", "editor.modal"},
                 {"ic", "editor.ignore_case"}, {"ignorecase", "editor.ignore_case"}, {"scs", "editor.smart_case"}, {"smartcase", "editor.smart_case"},
                 {"list", "editor.whitespace"}, {"cc", "editor.ruler"}, {"colorcolumn", "editor.ruler"},
                 {"wrap", "editor.soft_wrap"}, {"spell", "editor.spell_check"},
                 {"cb", "editor.clipboard"}, {"clipboard", "editor.clipboard"}, {"ul", "editor.undo_levels"}, {"undolevels", "editor.undo_levels"}};


}  // namespace script
using namespace script;


// The functions Lua calls (a friend of App's; src/editor/luaapi.cpp).
struct ScriptApi;

// A list of rows (strings, or tables of a row's fields) as a panel's (appplugin.cpp).
void script_panel_rows(lua_State* L, int t, App::ScriptUi::Panel& p);

namespace script {


inline App* app_of(lua_State* L) { return *static_cast<App**>(lua_getextraspace(L)); }

inline int traceback(lua_State* L) {
    const char* msg = lua_tostring(L, 1);
    if (!msg) msg = lua_type(L, 1) == LUA_TNIL ? "error (nil)" : "error (not a string)";
    luaL_traceback(L, L, msg, 1);
    return 1;
}


// The API, put into a Lua state: the table `blit` (and blit.opt, blit.ui,
// blit.fs, blit.build, blit.project in it) left on the stack, print and
// os.exit made blit's; and the hook that stops a script that runs too long
// (src/editor/luaapi.cpp).
// What a completion or hover source's `done` is (its upvalues: the buffer,
// where, the source's id).
int complete_done(lua_State* L);
int hover_done(lua_State* L);
extern const luaL_Reg kTop[], kUi[], kFs[], kBuild[], kProject[], kTests[], kPanel[], kToolbar[], kStatus[], kMenu[], kTheme[], kPlugin[], kTree[], kDoc[], kComplete[], kHover[], kLayout[], kQuickfix[], kSecret[], kSerial[], kDebug[], kVivado[], kPane[], kShare[], kGit[], kLsp[], kDiagnostics[];
extern const char* const kPrelude;
void open_api(lua_State* L);
void count_hook(lua_State* L, lua_Debug* ar);
// JSON text as a Lua value, on the stack (nil: null, or not JSON). (luaapi.cpp)
void push_json_text(lua_State* L, std::string text);

}  // namespace script

}  // namespace blit

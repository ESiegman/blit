#pragma once
// Lua's headers, and small helpers over its stack shared by the scripting's
// code (src/app/applua.cpp runs the scripts, src/editor/luaapi*.cpp is
// what they can call, appplugin.cpp reads the plugins' values): a value
// read as a string, a number, a table's field, a list of strings or tasks,
// a value as TOML writes it, a setting's value pushed. Nothing of App's:
// applua.hpp adds what needs it.
#include <lua.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "common.hpp"
#include "config.hpp"
#include "scripthooks.hpp"

namespace blit {

// (Helpers of these two files alone: in a namespace of their own, so that
// each file may use some of them and not others.)
namespace script {

static_assert(kNoRef == LUA_NOREF);
// A wave tab's value (a key: wavescript.hpp) as a translator is given it (luaapi_waves.cpp).
void push_wave_key(lua_State* L, std::string_view key, bool takes_x);
// What went wrong in the function Lua called, for api<>() to raise once
// that function has returned.
inline char g_err[1024];
// How many of blit's API functions are running, one inside another (api<>):
// while one is, the allocator never refuses Lua memory (applua.cpp).
inline int g_in_api = 0;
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
// A field that is a string or a list of them.
inline std::vector<std::string> field_strings(lua_State* L, int t, const char* name) {
    std::vector<std::string> out;
    if (field(L, t, name) == LUA_TSTRING) out.emplace_back(str_at(L, -1));
    else out = strings_at(L, -1);
    lua_pop(L, 1);
    return out;
}
// Tasks from a list: {name =, cmd =, cwd =, default =, problems =, needs =,
// watch =, service =, ready = {port =, url =, command =, output =, file =,
// timeout =}} each, or a command alone.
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
            task.problems = field_strings(L, -1, "problems");  // (or "none")
            task.needs = field_strings(L, -1, "needs");
            task.watch = field_strings(L, -1, "watch");
            task.service = field_bool(L, -1, "service", false);
            if (field(L, -1, "ready") == LUA_TTABLE) {
                task.service = true;
                task.ready.port = static_cast<int>(std::clamp<i64>(field_int(L, -1, "port", 0), 0, 65535));
                task.ready.url = field_str(L, -1, "url");
                task.ready.command = field_str(L, -1, "command");
                task.ready.output = field_str(L, -1, "output");
                task.ready.file = field_str(L, -1, "file");
                task.ready.timeout_s = static_cast<u32>(std::clamp<i64>(field_int(L, -1, "timeout", task.ready.timeout_s), 1, 86'400));
            }
            lua_pop(L, 1);
            task.lasting = task.service;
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
                 {"wrap", "editor.soft_wrap"}, {"spell", "editor.spell_check"}, {"spl", "editor.spell_language"}, {"spelllang", "editor.spell_language"},
                 {"cb", "editor.clipboard"}, {"clipboard", "editor.clipboard"}, {"ul", "editor.undo_levels"}, {"undolevels", "editor.undo_levels"}};



// What a completion or hover source's `done` is (its upvalues: the buffer,
// where, the source's id). (src/editor/luaapi_lsp.cpp)
int complete_done(lua_State* L);
int hover_done(lua_State* L);
// A picker's preview's `done` (its upvalue: which asking), and a snippet's
// c.plain (src/editor/luaapi.cpp).
int preview_done(lua_State* L);
int snippet_plain(lua_State* L);
// ------------------------------------------------ blit.opt
// Its names, sections and tables, as the scripts set them (luaapi.cpp) and
// as a folder's own settings are read (folderopts.cpp): one reading of both.

// The sections of blit.opt whose names are the user's own, and what each
// name in them is set to, as lua-language-server's types say it.
inline constexpr struct {
    std::string_view name;
    const char* type;
} kOpenSections[] = {
    {"themes", "table<string, table>"},
    {"lsp.servers", "table<string, table>"},
    {"syntax.grammars", "table<string, table>"},
    {"syntax.styles", "table<string, string>"},
    {"format.programs", "table<string, string|string[]>"},
    {"remote.hosts", "table<string, table>"},
    {"remote.ports", "table<string, table>"},
    {"paths.map", "table<string, string>"},
    {"git.forges", "table<string, string>"},
    {"git.forge_urls", "table<string, string>"},
};

inline bool opt_is_key(std::string_view key) {
    return std::ranges::any_of(config_keys(), [&](const char* k) { return key == k; });
}

// Whether names go on from this one: some setting's do, or it is an open section's or in one.
inline bool opt_is_section(std::string_view key) {
    const auto under = [](std::string_view name, std::string_view section) { return name.size() > section.size() && name.starts_with(section) && name[section.size()] == '.'; };
    return std::ranges::any_of(config_keys(), [&](const char* k) { return under(k, key); }) ||
           std::ranges::any_of(kOpenSections, [&](const auto& open) { return key == open.name || under(key, open.name); });
}

// A section's table, on the stack: each of the two functions has the
// section's name as its upvalue (opt_name).
inline void opt_section(lua_State* L, std::string_view prefix, lua_CFunction index, lua_CFunction newindex) {
    lua_newtable(L);
    lua_createtable(L, 0, 2);
    lua_pushlstring(L, prefix.data(), prefix.size());
    lua_pushcclosure(L, index, 1);
    lua_setfield(L, -2, "__index");
    lua_pushlstring(L, prefix.data(), prefix.size());
    lua_pushcclosure(L, newindex, 1);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
}

// The setting's whole name: the section's (the upvalue), a dot, the field's.
inline std::string opt_name(lua_State* L, int field) {
    const std::string_view prefix = str_at(L, lua_upvalueindex(1));
    lua_pushvalue(L, field);  // (a copy: a number made a string in place would not do)
    std::string name = (prefix.empty() ? std::string() : std::string(prefix) + ".") + std::string(str_at(L, -1));
    lua_pop(L, 1);
    return name;
}

// A setting set to the value at `value`: `set` is given its name, where the
// value is and the value as TOML has it. A table of fields (not a list) sets
// each by its name under this one. False once `set` says so, or where the
// value is no setting's: *why says it (for the caller to raise once nothing
// of C++'s is left to unwind).
template <class Set>
bool opt_each(lua_State* L, const std::string& key, int value, std::string* why, const Set& set, int depth = 0) {
    if (depth > 16 || !lua_checkstack(L, 8)) return *why = key + ": settings are nested too deeply", false;
    value = lua_absindex(L, value);
    if (lua_istable(L, value)) {
        const bool list = lua_rawgeti(L, value, 1) != LUA_TNIL;
        lua_pop(L, 1);
        lua_pushnil(L);
        const bool any = lua_next(L, value);
        if (any) lua_pop(L, 2);
        if (!list && any) {
            lua_pushnil(L);
            while (lua_next(L, value)) {
                lua_pushvalue(L, -2);
                const std::string sub = key + "." + std::string(str_at(L, -1));
                lua_pop(L, 1);
                if (!opt_each(L, sub, -1, why, set, depth + 1)) return false;
                lua_pop(L, 1);
            }
            return true;
        }
    }
    std::string text;
    if (!toml_of(L, value, &text)) return *why = key + ": a setting is true or false, a number, a string or a list of strings", false;
    return set(key, value, text);
}

}  // namespace script
using namespace script;

// A list of rows (strings, or tables of a row's fields) as a panel's (appplugin.cpp).
void script_panel_rows(lua_State* L, int t, ScriptUi::Panel& p);

}  // namespace blit

// The functions scripts call: the table `blit`, its own functions (kTop),
// blit.opt and blit.ui; and the tables every area adds to it (each area's
// are in its own file, luaapi_AREA.cpp: luaapi.hpp, BLIT_LUA). How the
// scripts are run, and why nothing here lets Lua raise an error while one
// of its variables is alive, is in src/app/applua.cpp.
#include "luaapi.hpp"
#include "numbuf.hpp"

#include <cstring>
#include <functional>
#include <map>
#include <set>

#include "calc.hpp"
#include "git.hpp"
#include "appscriptdocs.hpp"
#include "loginpath.hpp"
#include "luamarks.hpp"
#include "paths.hpp"
#include "sample.hpp"
#include "scriptdoc.hpp"
#include "settingdocs.hpp"
#include "vim.hpp"

namespace blit {

// ---------------------------------------------------------------- the API

namespace {
int noop(lua_State*) { return 0; }
struct CoreLua;
}  // namespace

// (The tables kTop and kPrelude are below: open_table installs them.)
namespace script {
extern const luaL_Reg kTop[];
extern const char* const kPrelude;
}  // namespace script

namespace {
// The sections of blit.opt whose names are the user's own, and what each
// name in them is set to, as lua-language-server's types say it.
constexpr struct {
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
}  // namespace

template <>
struct ScriptApi::Area<CoreLua> : ScriptApi {
    // Whether a task that runs a slice at a time may stop here and go on at
    // the next turn: in Lua of its own (not in a coroutine it made, in a
    // function that Lua's library calls, nor in the Lua blit.async is made of).
    static bool may_yield(lua_State* L, const App::ScriptUi& s) {
        if (L != s.task || s.acting || !lua_isyieldable(L)) return false;
        lua_Debug at;
        return lua_getstack(L, 0, &at) && lua_getinfo(L, "S", &at) && at.source && std::string_view(at.source) != "=?" && std::string_view(at.source) != "=blit";
    }

    static void hook_set(lua_State* L) {
        const App::ScriptUi& s = ui(L);
        lua_sethook(L, hook, LUA_MASKCOUNT | (s.debug && s.debug->armed() ? LUA_MASKLINE | LUA_MASKCALL : 0), 10000);
    }

    static void hook(lua_State* L, lua_Debug* ar) {
        App::ScriptUi& s = ui(L);
        if (ar->event != LUA_HOOKCOUNT) {  // (a line, a call: the debugger's)
            if (s.debug && s.debug->armed()) s.debug->hook(L, ar);
            else hook_set(L);  // (a coroutine from when it was)
            return;
        }
        const u64 now = s.deadline ? now_ns() : 0;
        bool late = s.deadline && now > s.deadline;
        const char* limit = s.limit;
        if (const auto it = late || L == s.L || !s.task ? s.sliced.end() : s.sliced.find(s.task); it != s.sliced.end()) {
            // What blit asked for (a provider's marks): its slice used up, it
            // yields; one that cannot is stopped once it has held blit up as
            // long as a handler of typing may, and any once it has run as
            // long, all its slices together, as a script may.
            const ScriptUi::Slice& x = it->second;
            const u64 ran = now > x.from ? now - x.from : 0;
            const Config& cfg = app(L).cfg_;
            const auto ns = [](float ms) { return static_cast<u64>(ms) * 1'000'000; };
            if (x.used + ran > ns(std::max(100.0f, cfg.script_timeout_ms))) {
                late = true, limit = "script.timeout_ms";
            } else if (now > x.until && may_yield(L, s)) {
                lua_yield(L, 0);  // (from a hook: it comes back here, and yields as the hook returns)
                return;
            } else if (ran > ns(std::max(10.0f, cfg.script_input_timeout_ms))) {
                late = true, limit = "script.input_timeout_ms";
            }
        }
        // (A coroutine stopped once that went on: back to its usual pace.)
        if (!late && lua_gethookcount(L) == 1) hook_set(L);
        bool full = false;
        if (!late && s.mem_limit && s.mem_used > s.mem_limit) {
            // Past script.memory_mb by what blit's own functions made for
            // it (the allocator refuses no memory inside them): what can be
            // let go of is, and if that is not enough the script is stopped.
            lua_gc(L, LUA_GCCOLLECT);
            full = s.mem_used > s.mem_limit;
        }
        if (!late && !full) return;
        // From now on at every instruction (script_call puts the usual
        // count back): a pcall that catches this is left at its very next
        // instruction with the same error, and so on out to blit's own
        // call, however many pcalls the script has round its loop.
        if (late) lua_sethook(L, hook, LUA_MASKCOUNT, 1);
        {  // (named by the plugin whose Lua it was, the first on the stack; a block, so the string is gone before lua_error jumps, and counted as blit's own, so no memory is refused in it)
            ++script::g_in_api;
            std::string who;
            lua_Debug at;
            for (int level = 0; who.empty() && !s.plugins.empty() && lua_getstack(L, level, &at); ++level)
                if (lua_getinfo(L, "S", &at) && at.source && at.source[0] == '@') who = s.owner_of_source(at.source);
            std::string what;
            if (late) what = (who.empty() ? std::string("a script ") : "the plugin " + who + " ") + "ran for longer than " + limit;
            else what = script::script_memory_said(s, who);
            if (lua_getstack(L, 0, &at) && lua_getinfo(L, "Sl", &at) && at.currentline > 0)
                lua_pushfstring(L, "%s:%d: stopped: %s", at.short_src, at.currentline, what.c_str());
            else
                lua_pushfstring(L, "stopped: %s", what.c_str());
            --script::g_in_api;
        }
        lua_error(L);
    }

    // ------------------------------------------------ blit.opt
    // Every setting of the settings file, by the same names: blit.opt.font.size.
    // A name some setting's goes on from is a section, a table of its own (and
    // a few are open-ended: their names are the user's, as lsp.servers.NAME).
    static bool opt_is_key(std::string_view key) {
        for (const char* k : config_keys())
            if (key == k) return true;
        return false;
    }

    static bool opt_is_section(std::string_view key) {
        for (const char* k : config_keys()) {
            const std::string_view name(k);
            if (name.size() > key.size() && name.starts_with(key) && name[key.size()] == '.') return true;
        }
        for (const auto& [open, type] : kOpenSections)
            if (key == open || (key.size() > open.size() && key.starts_with(open) && key[open.size()] == '.')) return true;
        return false;
    }

    // The table of a section (made once), on the stack.
    static void push_section(lua_State* L, std::string_view prefix) {
        App::ScriptUi& s = ui(L);
        lua_rawgeti(L, LUA_REGISTRYINDEX, s.opt_sections);
        lua_pushlstring(L, prefix.data(), prefix.size());
        if (lua_rawget(L, -2) == LUA_TTABLE) {
            lua_remove(L, -2);
            return;
        }
        lua_pop(L, 1);
        lua_newtable(L);
        lua_createtable(L, 0, 2);
        lua_pushlstring(L, prefix.data(), prefix.size());
        lua_pushcclosure(L, api<opt_index>, 1);
        lua_setfield(L, -2, "__index");
        lua_pushlstring(L, prefix.data(), prefix.size());
        lua_pushcclosure(L, api<opt_newindex>, 1);
        lua_setfield(L, -2, "__newindex");
        lua_setmetatable(L, -2);
        lua_pushlstring(L, prefix.data(), prefix.size());
        lua_pushvalue(L, -2);
        lua_rawset(L, -4);
        lua_remove(L, -2);
    }

    // The setting's whole name: the section's, a dot, the field's.
    static std::string opt_name(lua_State* L, int field) {
        const std::string_view prefix = str_at(L, lua_upvalueindex(1));
        lua_pushvalue(L, field);  // (a copy: a number made a string in place would not do)
        std::string name = (prefix.empty() ? std::string() : std::string(prefix) + ".") + std::string(str_at(L, -1));
        lua_pop(L, 1);
        return name;
    }

    static int opt_index(lua_State* L) {
        if (!is_str(L, 2) && lua_type(L, 2) != LUA_TNUMBER) return 0;
        const std::string key = opt_name(L, 2);
        if (opt_is_key(key)) push_value(L, config_get(app(L).cfg_, key));
        else if (opt_is_section(key)) push_section(L, key);
        else lua_pushnil(L);
        return 1;
    }

    // A setting set: a table of fields (not a list) sets each, by its name under this one.
    static int opt_put(lua_State* L, const std::string& key, int value, const std::string& where, int depth = 0) {
        if (depth > 16 || !lua_checkstack(L, 8)) return fail("%s: settings are nested too deeply", key.c_str());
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
                    if (opt_put(L, sub, -1, where, depth + 1) < 0) return -1;
                    lua_pop(L, 1);
                }
                return 0;
            }
        }
        std::string text;
        if (!toml_of(L, value, &text)) return fail("%s: a setting is true or false, a number, a string or a list of strings", key.c_str());
        const std::string wrong = app(L).script_set(key, text, where);
        if (wrong.empty()) ui(L).setting_owners[key] = owner(L);
        if (!wrong.empty()) {
            std::string said = wrong.substr(0, wrong.size() - (wrong.ends_with('\n') ? 1 : 0));
            if (said.starts_with(where + ": ")) said.erase(0, where.size() + 2);  // (the error is raised with its place)
            return fail("%s", said.c_str());
        }
        return 0;
    }

    static int opt_newindex(lua_State* L) {
        if (!is_str(L, 2)) return fail("blit.opt: a setting's name is a string");
        // Where it was set: the first place on the stack that is Lua's.
        std::string where = "script";
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "Sl", &ar);
            if (ar.currentline > 0) {
                // (The file's whole name: short_src keeps only the end of a
                // long one, and the system's init.lua is known by its path.)
                where = (ar.source && ar.source[0] == '@' ? std::string(ar.source + 1) : std::string(ar.short_src)) + ":" + std::to_string(ar.currentline);
                break;
            }
        }
        return opt_put(L, opt_name(L, 2), 3, where);
    }

    // blit.keys["Show Build"] = "<C-S-y>" (a list for more than one, false
    // for none): a command's keys, wherever they are shown and run.
    static int keys_newindex(lua_State* L) {
        if (!is_str(L, 2)) return fail("blit.keys: a command's name (as the command search has it) is a string");
        const std::string title(str_at(L, 2));
        std::vector<std::string> chords;
        bool none = false;
        if (lua_isboolean(L, 3) && !lua_toboolean(L, 3)) none = true;
        else if (is_str(L, 3)) chords.emplace_back(str_at(L, 3));
        else if (lua_istable(L, 3)) {
            for (lua_Integer i = 1;; ++i) {
                lua_rawgeti(L, 3, i);
                if (lua_isnil(L, -1)) {
                    lua_pop(L, 1);
                    break;
                }
                if (!is_str(L, -1)) return fail("blit.keys[\"%s\"]: each key is a string, as \"<C-S-y>\"", title.c_str());
                chords.emplace_back(str_at(L, -1));
                lua_pop(L, 1);
            }
        } else {
            return fail("blit.keys[\"%s\"]: a key (\"<C-S-y>\"), a list of them, or false for none", title.c_str());
        }
        // (One that is wrong is said, and is in "Show the key conflicts"; the
        // rest of the file still runs.)
        std::string chord_error;
        const std::string wrong = app(L).command_keys_set(title, none ? nullptr : &chords, &chord_error);
        const std::string where = place(L);
        ui(L).command_asked({"blit.keys", title, chords, chord_error, owner(L), where});
        if (!app(L).commands_) return 0;  // (init.lua, before there are commands: given once they are made, commands_create)
        if (!wrong.empty()) app(L).notify((where.empty() ? std::string() : where + ": ") + wrong, 2);
        return 0;
    }

    // ------------------------------------------------ text, for showing
    // tostring(v), protected (its __tostring may fail): "?" if it does.
    static int tostring_raw(lua_State* L) {
        luaL_tolstring(L, 1, nullptr);
        return 1;
    }

    static std::string shown_plain(lua_State* L, int i) {
        i = lua_absindex(L, i);
        lua_pushcfunction(L, tostring_raw);
        lua_pushvalue(L, i);
        if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
            lua_pop(L, 1);
            return "?";
        }
        std::string out(str_at(L, -1));
        lua_pop(L, 1);
        return out;
    }

    static std::string quoted_lua(std::string_view s) {
        std::string out = "\"";
        for (const char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                case '\0': out += "\\0"; break;
                default: out += c;
            }
        }
        return out + "\"";
    }

    // blit.inspect: a value as Lua would write it; tables by their fields,
    // on one line when that is short, a level deeper each.
    static std::string inspected(lua_State* L, int i, const std::string& indent, int level, int depth, std::vector<const void*>& seen) {
        i = lua_absindex(L, i);
        const int type = lua_type(L, i);
        if (type == LUA_TSTRING) return quoted_lua(str_at(L, i));
        if (type != LUA_TTABLE) return shown_plain(L, i);
        const void* const at = lua_topointer(L, i);
        if (std::find(seen.begin(), seen.end(), at) != seen.end()) return "<cycle>";
        if (level > depth || !lua_checkstack(L, 8)) return "{...}";
        seen.push_back(at);
        std::vector<std::string> parts;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, i));
        for (lua_Integer k = 1; k <= n; ++k) {
            lua_rawgeti(L, i, k);
            parts.push_back(inspected(L, -1, indent + "  ", level + 1, depth, seen));
            lua_pop(L, 1);
        }
        // The other fields, by their names (as text): the keys kept in a table of their own meanwhile.
        lua_newtable(L);
        const int keys = lua_gettop(L);
        std::vector<std::pair<std::string, int>> names;
        lua_pushnil(L);
        while (lua_next(L, i)) {
            lua_pop(L, 1);
            lua_Integer as_int = 0;
            if (lua_isinteger(L, -1) && (as_int = lua_tointeger(L, -1)) >= 1 && as_int <= n) continue;
            lua_pushvalue(L, -1);
            const int slot = static_cast<int>(names.size()) + 1;
            lua_rawseti(L, keys, slot);
            names.emplace_back(shown_plain(L, -1), slot);
        }
        std::sort(names.begin(), names.end());
        for (const auto& [name, slot] : names) {
            lua_rawgeti(L, keys, slot);
            const bool plain_name = lua_type(L, -1) == LUA_TSTRING && !name.empty() && (std::isalpha(static_cast<u8>(name[0])) || name[0] == '_') &&
                                    std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<u8>(c)) || c == '_'; });
            std::string part = plain_name ? name : "[" + inspected(L, -1, indent, level + 1, depth, seen) + "]";
            lua_rawget(L, i);
            part += " = " + inspected(L, -1, indent + "  ", level + 1, depth, seen);
            lua_pop(L, 1);
            parts.push_back(std::move(part));
        }
        lua_pop(L, 1);  // (the keys)
        seen.pop_back();
        if (parts.empty()) return "{}";
        std::string one = "{ ";
        for (size_t k = 0; k < parts.size(); ++k) one += (k ? ", " : "") + parts[k];
        one += " }";
        if (one.size() <= 72 && one.find('\n') == std::string::npos) return one;
        std::string many = "{\n";
        for (size_t k = 0; k < parts.size(); ++k) many += indent + "  " + parts[k] + (k + 1 < parts.size() ? ",\n" : "\n");
        return many + indent + "}";
    }

    // blit.inspect(value, depth)
    static int inspect(lua_State* L) {
        const lua_Integer depth = luaL_optinteger(L, 2, 6);
        lua_settop(L, 1);
        std::vector<const void*> seen;
        const std::string out = inspected(L, 1, "", 1, static_cast<int>(depth), seen);
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }

    // print(...): to blit's messages, as tostring writes each, tabs between.
    static int print(lua_State* L) {
        const int n = lua_gettop(L);
        luaL_Buffer b;
        luaL_buffinit(L, &b);
        for (int i = 1; i <= n; ++i) {
            if (i > 1) luaL_addchar(&b, '\t');
            luaL_tolstring(L, i, nullptr);
            luaL_addvalue(&b);
        }
        luaL_pushresult(&b);
        app(L).notify(std::string(str_at(L, -1)));
        return 0;
    }

    // os.exit(): blit quits (as :qa does) rather than going without a word.
    static int os_exit(lua_State* L) {
        lua_settop(L, 0);
        lua_pushliteral(L, "qa");
        return cmd(L);
    }

    // blit.split(s, sep, plain): the pieces between each sep (a Lua pattern, or plain text).
    static int split(lua_State* L) {
        size_t len = 0;
        const char* text = luaL_checklstring(L, 1, &len);
        if (lua_isnoneornil(L, 2)) {
            lua_settop(L, 1);
            lua_pushliteral(L, "%s+");
        }
        luaL_checkstring(L, 2);
        const bool plain = lua_toboolean(L, 3);
        lua_settop(L, 2);
        lua_newtable(L);  // 3: the pieces
        lua_getglobal(L, "string");
        lua_getfield(L, -1, "find");
        lua_remove(L, -2);  // 4: string.find
        lua_Integer at = 1, count = 0;
        for (;;) {
            lua_pushvalue(L, 4);
            lua_pushvalue(L, 1);
            lua_pushvalue(L, 2);
            lua_pushinteger(L, at);
            lua_pushboolean(L, plain);
            lua_call(L, 4, 2);
            if (lua_isnil(L, -2)) {
                lua_pop(L, 2);
                const size_t from = static_cast<size_t>(std::min<lua_Integer>(at - 1, static_cast<lua_Integer>(len)));
                lua_pushlstring(L, text + from, len - from);
                lua_rawseti(L, 3, ++count);
                break;
            }
            const lua_Integer i = lua_tointeger(L, -2);
            lua_Integer j = lua_tointeger(L, -1);
            lua_pop(L, 2);
            if (j < i) j = i;
            const size_t from = static_cast<size_t>(std::min<lua_Integer>(at - 1, static_cast<lua_Integer>(len)));
            const size_t to = static_cast<size_t>(std::clamp<lua_Integer>(i - 1, static_cast<lua_Integer>(from), static_cast<lua_Integer>(len)));
            lua_pushlstring(L, text + from, to - from);
            lua_rawseti(L, 3, ++count);
            at = j + 1;
        }
        lua_settop(L, 3);
        return 1;
    }

    // blit.trim(s): without the white space at either end.
    static int trim(lua_State* L) {
        size_t len = 0;
        const char* text = luaL_checklstring(L, 1, &len);
        auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; };
        size_t a = 0, b = len;
        while (a < b && space(text[a])) ++a;
        while (b > a && space(text[b - 1])) --b;
        lua_pushlstring(L, text + a, b - a);
        return 1;
    }

    // blit.calc("0x10 << 2"): the calculator's answer (a number), or nil
    // and why it cannot be worked out.
    static int calc(lua_State* L) {
        CalcValue v;
        std::string why;
        if (!calc_eval(luaL_checkstring(L, 1), &v, &why)) {
            lua_pushnil(L);
            lua_pushlstring(L, why.data(), why.size());
            return 2;
        }
        if (v.is_float) lua_pushnumber(L, v.f);
        else lua_pushinteger(L, static_cast<lua_Integer>(v.i));
        return 1;
    }

    // blit.clipboard_history(): what was copied and yanked, newest first
    // (the texts the clipboard history lists).
    static int clipboard_history(lua_State* L) {
        const App& a = app(L);
        lua_createtable(L, static_cast<int>(a.clip_hist_.size()), 0);
        for (size_t i = 0; i < a.clip_hist_.size(); ++i) {
            lua_pushlstring(L, a.clip_hist_[i].text.data(), a.clip_hist_[i].text.size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    // :lua and := : an expression's values shown, or the code run.
    static int eval(lua_State* L) {
        size_t len = 0;
        const char* code = luaL_checklstring(L, 1, &len);
        lua_settop(L, 1);
        lua_pushliteral(L, "return ");
        lua_pushvalue(L, 1);
        lua_concat(L, 2);
        size_t n = 0;
        const char* expr = lua_tolstring(L, 2, &n);
        if (luaL_loadbufferx(L, expr, n, "=(:lua)", "t") == LUA_OK) {
            lua_call(L, 0, LUA_MULTRET);
            const int results = lua_gettop(L) - 2;
            if (results > 0) {
                std::string out;
                std::vector<const void*> seen;
                for (int i = 3; i <= lua_gettop(L); ++i) out += (i > 3 ? "\t" : "") + inspected(L, i, "", 1, 6, seen);
                app(L).notify(out);
            }
            return 0;
        }
        lua_settop(L, 1);
        if (luaL_loadbufferx(L, code, len, "=(:lua)", "t") != LUA_OK) return lua_error(L);  // (its message as it is)
        lua_call(L, 0, 0);
        return 0;
    }

    // ------------------------------------------------ keys, commands, events, timers, as scripts call them
    // A mode, or a list of them ({"n", "v"}), as one string ("nv").
    static void push_modes(lua_State* L, int i) {
        if (is_str(L, i)) {
            lua_pushvalue(L, i);
        } else if (lua_istable(L, i)) {
            luaL_Buffer b;
            luaL_buffinit(L, &b);
            const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, i));
            for (lua_Integer k = 1; k <= n; ++k)
                if (lua_rawgeti(L, i, k) == LUA_TSTRING) luaL_addvalue(&b);
                else lua_pop(L, 1);
            luaL_pushresult(&b);
        } else {
            lua_pushliteral(L, "");
        }
    }

    // A list of names ({"BufEnter", "BufLeave"}) as one ("BufEnter,BufLeave"), in place.
    static void join_in_place(lua_State* L, int i) {
        if (!lua_istable(L, i)) return;
        i = lua_absindex(L, i);
        luaL_Buffer b;
        luaL_buffinit(L, &b);
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, i));
        for (lua_Integer k = 1; k <= n; ++k) {
            if (k > 1) luaL_addchar(&b, ',');
            if (lua_rawgeti(L, i, k) == LUA_TSTRING) luaL_addvalue(&b);
            else lua_pop(L, 1);
        }
        luaL_pushresult(&b);
        lua_replace(L, i);
    }

    // blit.map(mode, lhs, rhs, opts): opts are remap (or noremap) and desc.
    static int map_keys(lua_State* L) {
        lua_settop(L, 4);
        push_modes(L, 1);
        lua_replace(L, 1);
        bool remap = false;
        if (field(L, 4, "remap") != LUA_TNIL) {
            remap = lua_toboolean(L, -1);
        } else if (field(L, 4, "noremap") != LUA_TNIL) {
            remap = !lua_toboolean(L, -1);
            lua_pop(L, 1);
        } else {
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        field(L, 4, "desc");
        field(L, 4, "buffer");
        field(L, 4, "context");
        lua_pushboolean(L, remap);
        lua_replace(L, 4);  // (modes, lhs, rhs, remap, desc, buffer, context)
        return map(L);
    }

    static int unmap_keys(lua_State* L) {
        lua_settop(L, 3);
        push_modes(L, 1);
        lua_replace(L, 1);
        field(L, 3, "buffer");
        field(L, 3, "context");
        lua_remove(L, 3);  // (modes, lhs, buffer, context)
        return unmap(L);
    }

    // A mapping's context, as blit.map's opts give it: "" for the text
    // ("editor"), "files" for "tree". False for one that is not a word.
    static bool context_of(lua_State* L, int i, std::string* out) {
        out->clear();
        if (lua_isnoneornil(L, i)) return true;
        if (!is_str(L, i)) return false;
        std::string c(str_at(L, i));
        for (char& ch : c) ch = static_cast<char>(std::tolower(static_cast<u8>(ch)));
        if (c == "editor" || c == "text") c.clear();
        if (c == "tree" || c == "explorer") c = "files";
        for (const char ch : c)
            if (!std::isalnum(static_cast<u8>(ch)) && ch != '_' && ch != '-' && ch != '.') return false;
        *out = std::move(c);
        return true;
    }

    // blit.on(events, opts, fn), or blit.on(events, fn): opts are pattern, once, group.
    static int on_events(lua_State* L) {
        lua_settop(L, 3);
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            lua_replace(L, 3);
            lua_newtable(L);
            lua_replace(L, 2);
        }
        join_in_place(L, 1);
        field(L, 2, "pattern");
        join_in_place(L, -1);
        field(L, 2, "once");
        lua_pushboolean(L, lua_toboolean(L, -1));
        lua_replace(L, -2);
        field(L, 2, "group");
        lua_pushvalue(L, 3);
        lua_remove(L, 3);
        lua_remove(L, 2);  // (events, pattern, once, group, fn)
        return on(L);
    }

    // blit.group(name): the handlers of that group gone, and its name.
    static int group(lua_State* L) {
        lua_settop(L, 1);
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.group: a group's name is wanted");
        if (const int r = off(L); r < 0) return r;
        lua_settop(L, 1);
        return 1;
    }

    static int defer(lua_State* L) {  // blit.defer(ms, fn)
        lua_settop(L, 2);
        lua_pushinteger(L, 0);
        lua_insert(L, 2);
        return timer(L);
    }

    static int every(lua_State* L) {  // blit.every(ms, fn)
        lua_settop(L, 2);
        lua_pushvalue(L, 1);
        lua_insert(L, 2);
        return timer(L);
    }

    static int schedule(lua_State* L) {  // blit.schedule(fn)
        lua_settop(L, 1);
        lua_pushinteger(L, 0);
        lua_insert(L, 1);
        lua_pushinteger(L, 0);
        lua_insert(L, 1);
        return timer(L);
    }

    // blit.ui.select(items, opts, fn), or (items, fn): opts are prompt, format
    // and preview (a function that gives what to show of the item chosen).
    static int ui_select(lua_State* L) {
        lua_settop(L, 3);
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            lua_replace(L, 3);
            lua_newtable(L);
            lua_replace(L, 2);
        }
        if (!lua_istable(L, 1)) return fail("blit.ui.select: a list of items is wanted");
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
        lua_createtable(L, static_cast<int>(n), 0);  // 4: what is shown of each
        field(L, 2, "format");                       // 5
        for (lua_Integer k = 1; k <= n; ++k) {
            if (lua_isfunction(L, 5)) {
                lua_pushvalue(L, 5);
                lua_rawgeti(L, 1, k);
                lua_call(L, 1, 1);
            } else {
                lua_rawgeti(L, 1, k);
            }
            luaL_tolstring(L, -1, nullptr);
            lua_rawseti(L, 4, k);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (field(L, 2, "prompt") != LUA_TSTRING) {
            lua_pop(L, 1);
            lua_pushliteral(L, "Pick");
        }
        if (lua_isfunction(L, 3)) lua_pushvalue(L, 3);
        else lua_pushcfunction(L, noop);
        lua_pushvalue(L, 1);
        lua_insert(L, -4);  // (..., items, shown, prompt, fn)
        if (field(L, 2, "preview") != LUA_TNIL && !lua_isfunction(L, -1)) return fail("blit.ui.select: preview is a function");
        lua_rotate(L, 1, 5);
        lua_settop(L, 5);
        return select(L);
    }

    // blit.ui.input(opts, fn), or (fn): opts are prompt and default.
    static int ui_input(lua_State* L) {
        lua_settop(L, 2);
        if (lua_isfunction(L, 1)) {
            lua_pushvalue(L, 1);
            lua_replace(L, 2);
            lua_newtable(L);
            lua_replace(L, 1);
        }
        if (field(L, 1, "prompt") != LUA_TSTRING) {
            lua_pop(L, 1);
            lua_pushliteral(L, "Input");
        }
        if (field(L, 1, "default") != LUA_TSTRING) {
            lua_pop(L, 1);
            lua_pushliteral(L, "");
        }
        if (lua_isfunction(L, 2)) lua_pushvalue(L, 2);
        else lua_pushcfunction(L, noop);
        lua_rotate(L, 1, 3);
        lua_settop(L, 3);  // (prompt, default, fn)
        return input(L);
    }

    // The table `blit`, made (left on the stack); print and os.exit made blit's.
    static void open_table(lua_State* L) {
        App::ScriptUi& s = ui(L);
        lua_newtable(L);
        luaL_setfuncs(L, kTop, 0);
        // Every area's table (BLIT_LUA, in its luaapi_*.cpp), in the order of their numbers.
        for (const LuaTable& t : LuaTable::sorted()) {
            lua_newtable(L);
            luaL_setfuncs(L, t.funcs, 0);
            lua_setfield(L, -2, t.name);
        }
        lua_newtable(L);
        s.opt_sections = luaL_ref(L, LUA_REGISTRYINDEX);
        push_section(L, "");
        lua_setfield(L, -2, "opt");
        lua_newtable(L);
        lua_setfield(L, -2, "g");
        // blit.keys (its own table, empty: each key set goes to the command).
        lua_newtable(L);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, api<keys_newindex>);
        lua_setfield(L, -2, "__newindex");
        lua_setmetatable(L, -2);
        lua_setfield(L, -2, "keys");
        // blit.gpu.engines[host] (data only): the GPU's tools on that machine
        // ("here": this one), each the words its command starts with.
        // blit.gpu.insns[prefix] (data only): words of your own for the ISA
        // tab's instructions whose names start so (yours before blit's).
        lua_newtable(L);
        lua_newtable(L);
        lua_setfield(L, -2, "engines");
        lua_newtable(L);
        lua_setfield(L, -2, "insns");
        lua_setfield(L, -2, "gpu");
        // What is easier said in Lua: a panel's menu, the plugins' picker.
        if (luaL_loadbufferx(L, kPrelude, std::strlen(kPrelude), "=blit", "t") == LUA_OK) {
            lua_pushvalue(L, -2);
            if (lua_pcall(L, 1, 0, 0) != LUA_OK) lua_pop(L, 1);
        } else {
            lua_pop(L, 1);
        }
        // blit.async and the rest that is in Lua: with no line numbers, so that an error is said to be where the script called it.
        script::open_buffers(L);
        for (const char* const lua : {kAsyncLua, kStoreLua, kPipeLua, kHardwareLua, kWavesLua}) {
            std::string code;
            const auto put = [](lua_State*, const void* p, size_t n, void* to) {
                if (n) static_cast<std::string*>(to)->append(static_cast<const char*>(p), n);
                return 0;
            };
            const bool made = luaL_loadbufferx(L, lua, std::strlen(lua), "=blit", "t") == LUA_OK && lua_dump(L, put, &code, 1) == 0;
            lua_pop(L, 1);
            if (!made) continue;
            if (luaL_loadbufferx(L, code.data(), code.size(), "=blit", "b") == LUA_OK) {
                lua_pushvalue(L, -2);
                if (lua_pcall(L, 1, 0, 0) != LUA_OK) lua_pop(L, 1);
            } else {
                lua_pop(L, 1);
            }
        }
        lua_pushcfunction(L, api<print>);
        lua_setglobal(L, "print");
        lua_getglobal(L, "os");
        lua_pushcfunction(L, api<os_exit>);
        lua_setfield(L, -2, "exit");
        lua_pop(L, 1);
    }

    // _loads(path): a file about to be loaded by dofile, loadfile or
    // require, in the caller's name: a project's if the caller is (what of
    // the user's own it asks for, beside init.lua or a plugin's, stays the
    // user's, whoever asks first).
    static int loads(lua_State* L) {
        if (!is_str(L, 1)) return 0;
        App::ScriptUi& s = ui(L);
        const std::string path(str_at(L, 1)), project = project_of(L);
        const std::string whole = full_path(from_tilde(path)), root = full_path(from_tilde(project));
        const bool here = !project.empty() && whole.starts_with(root + "/.blit/");
        const auto under = [&](const std::string& dir) { return !dir.empty() && whole.starts_with(full_path(dir) + "/"); };
        if (project.empty() || (!here && (under(s.config_dir) || under(s.data_dir) || !s.owner_of_source("@" + path).empty()))) s.project_files.erase(path);
        else s.project_files[path] = project;
        return 0;
    }

    // ------------------------------------------------ plugins
    // blit.plug("owner/name"), or blit.plug({"owner/name" or url, name =, rev =}) -> its name.
    static int plug(lua_State* L) {
        if (!is_str(L, 1) && !lua_istable(L, 1)) return fail("blit.plug: a plugin is \"owner/name\" (on GitHub) or a git URL");
        std::string src, name, rev;
        if (is_str(L, 1)) {
            src = std::string(str_at(L, 1));
        } else {
            if (lua_rawgeti(L, 1, 1) == LUA_TSTRING) src = std::string(str_at(L, -1));
            lua_pop(L, 1);
            if (src.empty()) src = field_str(L, 1, "url");
            name = field_str(L, 1, "name");
            rev = field_str(L, 1, "rev");
        }
        if (src.empty()) return fail("blit.plug: a plugin is \"owner/name\" (on GitHub) or a git URL");
        std::string url = src;
        const size_t scheme = src.find("://");
        const bool has_scheme = scheme != std::string::npos && scheme > 0 && std::isalpha(static_cast<u8>(src[0]));
        if (!has_scheme && !src.starts_with("git@") && !src.starts_with("/") && !src.starts_with("~")) url = "https://github.com/" + src + ".git";
        if (name.empty()) {
            std::string base = src;
            while (base.size() > 1 && base.back() == '/') base.pop_back();
            const size_t cut = base.find_last_of("/:");
            name = cut == std::string::npos ? base : base.substr(cut + 1);
            if (name.ends_with(".git")) name.resize(name.size() - 4);
        }
        // (Its name is the folder it is kept in, under blit's plugins: one
        // name, nothing that climbs out. Its rev and URL go to git as such,
        // not as options.)
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != std::string::npos || name.starts_with("-"))
            return fail("blit.plug: \"%s\" is not a plugin's name (one folder's name: no / or ..)", name.c_str());
        if (url.starts_with("-") || rev.starts_with("-")) return fail("blit.plug: a URL or rev that starts with - is not taken");
        // (Named again, as :Reload runs init.lua again: the last one counts.)
        std::vector<ScriptUi::Plugin>& all = ui(L).declared;
        const auto had = std::ranges::find(all, name, &ScriptUi::Plugin::name);
        // (Another's of the same name: they would share one folder, and one's code be taken for the other's.)
        const auto same = [](std::string_view u) {
            while (u.ends_with('/')) u.remove_suffix(1);
            if (u.ends_with(".git")) u.remove_suffix(4);
            return u;
        };
        if (had != all.end() && same(had->url) != same(url))
            return fail("blit.plug: %s and %s are both called \"%s\": give one a name of its own, { \"%s\", name = \"...\" }", had->url.c_str(), url.c_str(), name.c_str(), src.c_str());
        if (had != all.end()) *had = {name, url, rev};
        else all.push_back({name, url, rev});
        lua_pushlstring(L, name.data(), name.size());
        return 1;
    }

    // blit.notify(message, level)
    static int notify(lua_State* L) {
        size_t n = 0;
        const char* s = luaL_tolstring(L, 1, &n);  // (before anything of ours is alive)
        int level = kInfo;
        if (is_str(L, 2)) {
            const std::string_view l = str_at(L, 2);
            level = l == "error" ? kError : (l == "warn" || l == "warning") ? kWarn : kInfo;
        } else if (lua_type(L, 2) == LUA_TNUMBER) {
            level = std::clamp(static_cast<int>(lua_tointeger(L, 2)), 0, 2);
        }
        app(L).notify(std::string(s, n), level);
        return 0;
    }

    // blit.cmd(line): a command line, as typed after ":".
    // blit.run(name): a command of the command search's, by its name or one
    // it had (the name whole, else the first that starts so). False: there is none.
    static int run_command(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.run: a command's name is wanted");
        App& a = app(L);
        if (!a.font_) return fail("blit.run: not until the window is up");
        const std::string_view name = str_at(L, 1);
        if (a.command_run_named(name, RunBy::kScript)) {
            lua_pushboolean(L, 1);
            return 1;
        }
        ui(L).command_asked({"blit.run", std::string(name), {}, {}, owner(L), place(L)});
        lua_pushboolean(L, 0);
        return 1;
    }

    static int cmd(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.cmd: a command line is wanted");
        App& a = app(L);
        if (!a.font_) return later(L, 'c');
        {
            const std::string line(str_at(L, 1));
            if (a.cfg_.modal) a.vim_attach();
            a.vim_->say({});
            a.vim_->ex(a.pane_->doc->ed, line);
            a.vim_after(Vim::kHandled);
        }
        const std::string& said = a.vim_->message();
        if (said.size() > 2 && said[0] == 'E' && std::isdigit(static_cast<u8>(said[1]))) return fail("%s", said.c_str());
        return 0;
    }

    // blit.normal(keys): keys for Vim, as they are (no mappings).
    static int normal(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.normal: keys are wanted");
        App& a = app(L);
        if (!a.font_) return later(L, 'n');
        if (!a.cfg_.modal) return fail("blit.normal: Vim's modes are off (editor.modal)");
        a.vim_attach();
        a.vim_->keys(a.pane_->doc->ed, str_at(L, 1));
        a.vim_after(Vim::kHandled);
        return 0;
    }

    // blit.feed(keys, remap): keys as if typed.
    static int feed(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.feed: keys are wanted");
        const bool remap = lua_toboolean(L, 2);
        App& a = app(L);
        if (!a.font_) return later(L, remap ? 'F' : 'f');
        std::string err;
        if (!a.script_feed(str_at(L, 1), remap, &err)) return fail("blit.feed: %s", err.c_str());
        return 0;
    }

    static int mode(lua_State* L) {
        const char m = app(L).script_mode_char();
        switch (m) {
            case 'n': lua_pushliteral(L, "n"); break;
            case 'o': lua_pushliteral(L, "no"); break;
            case 'i': lua_pushliteral(L, "i"); break;
            case 'R': lua_pushliteral(L, "R"); break;
            case 'v': lua_pushliteral(L, "v"); break;
            case 'V': lua_pushliteral(L, "V"); break;
            case 'b': lua_pushliteral(L, "\x16"); break;
            default: lua_pushliteral(L, "c"); break;
        }
        return 1;
    }

    static int count(lua_State* L) {
        lua_pushinteger(L, ui(L).count);
        return 1;
    }

    // Keys: blit._map(modes, lhs, rhs, remap, desc)
    static int map(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.map: a mode and keys are wanted");
        if (!is_str(L, 3) && !lua_isfunction(L, 3)) return fail("blit.map: what the keys do is keys (a string) or a function");
        const u8 modes = Keymaps::modes_of(str_at(L, 1));
        if (!modes) return fail("blit.map: unknown mode \"%s\" (n, i, v, x, o, c)", lua_tostring(L, 1));
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        int fn = LUA_NOREF;
        if (lua_isfunction(L, 3)) {
            lua_pushvalue(L, 3);
            fn = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        Keymaps::Map m;
        std::string err;
        if (!parse_keys(str_at(L, 2), a.cfg_.key_leader, &m.lhs, &err) || m.lhs.empty()) {
            s.unref(fn);
            return fail("blit.map: %s", err.empty() ? "no keys" : err.c_str());
        }
        m.modes = modes;
        m.fn = fn;
        if (is_str(L, 3)) {
            m.keys = std::string(str_at(L, 3));
            std::vector<MapKey> check;
            if (!parse_keys(m.keys, a.cfg_.key_leader, &check, &err)) return fail("blit.map: %s", err.c_str());
        }
        m.remap = lua_toboolean(L, 4);
        if (is_str(L, 5)) m.desc = std::string(str_at(L, 5));
        m.owner = owner(L);
        m.where = place(L);
        if (!context_of(L, 7, &m.context)) return s.unref(m.fn), fail("blit.map: a context is a name (\"terminal\", \"files\", \"git\", a panel's id)");
        if (!lua_isnoneornil(L, 6) && !(lua_isboolean(L, 6) && !lua_toboolean(L, 6))) {  // {buffer = true, 0 or a buffer}: only in it
            Doc* d = lua_isboolean(L, 6) ? a.pane_->doc : doc_at(L, 6);
            if (!d) return s.unref(m.fn), fail("blit.map: no such buffer");
            m.buf = d->id;
        }
        for (int gone : s.maps.set(std::move(m))) s.unref(gone);
        a.script_keys_ = true;
        return 0;
    }

    // blit._unmap(modes, lhs)
    static int unmap(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.unmap: a mode and keys are wanted");
        const u8 modes = Keymaps::modes_of(str_at(L, 1));
        if (!modes) return fail("blit.unmap: unknown mode \"%s\"", lua_tostring(L, 1));
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        std::vector<MapKey> lhs;
        if (!parse_keys(str_at(L, 2), a.cfg_.key_leader, &lhs)) return fail("blit.unmap: unknown keys");
        u64 buf = 0;
        if (!lua_isnoneornil(L, 3) && !(lua_isboolean(L, 3) && !lua_toboolean(L, 3))) {
            Doc* d = lua_isboolean(L, 3) ? a.pane_->doc : doc_at(L, 3);
            if (!d) return fail("blit.unmap: no such buffer");
            buf = d->id;
        }
        std::string context;
        if (!context_of(L, 4, &context)) return fail("blit.unmap: a context is a name");
        for (int gone : s.maps.remove(modes, lhs, buf, context)) s.unref(gone);
        a.script_keys_ = !s.maps.empty() || !s.pending.empty();
        return 0;
    }

    // blit._maps(): { {mode=, lhs=, rhs=, desc=}, ... }
    static int maps(lua_State* L) {
        const auto& all = ui(L).maps.all();
        lua_createtable(L, static_cast<int>(all.size()), 0);
        int i = 0;
        for (const Keymaps::Map& m : all) {
            lua_createtable(L, 0, 4);
            std::string modes;
            for (const auto& [bit_, letter] : {std::pair{Keymaps::kNormal, 'n'}, {Keymaps::kInsert, 'i'}, {Keymaps::kVisual, 'v'}, {Keymaps::kPending, 'o'}, {Keymaps::kCommand, 'c'}})
                if (m.modes & bit_) modes += letter;
            lua_pushlstring(L, modes.data(), modes.size());
            lua_setfield(L, -2, "mode");
            const std::string lhs = key_notation(m.lhs);
            lua_pushlstring(L, lhs.data(), lhs.size());
            lua_setfield(L, -2, "lhs");
            if (m.fn >= 0) lua_rawgeti(L, LUA_REGISTRYINDEX, m.fn);
            else lua_pushlstring(L, m.keys.data(), m.keys.size());
            lua_setfield(L, -2, "rhs");
            lua_pushlstring(L, m.desc.data(), m.desc.size());
            lua_setfield(L, -2, "desc");
            if (!m.context.empty()) {
                lua_pushlstring(L, m.context.data(), m.context.size());
                lua_setfield(L, -2, "context");
            }
            if (!m.owner.empty()) {
                lua_pushlstring(L, m.owner.data(), m.owner.size());
                lua_setfield(L, -2, "plugin");
            }
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }

    // Commands: blit._command(name, rhs, opts)
    static int command(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.command: a name is wanted");
        const std::string_view name = str_at(L, 1);
        if (name.empty() || !std::isupper(static_cast<u8>(name[0]))) return fail("blit.command: a command's name starts with a capital letter");
        for (const char c : name)
            if (!std::isalnum(static_cast<u8>(c)) && c != '_') return fail("blit.command: letters and digits only in a command's name");
        if (!is_str(L, 2) && !lua_isfunction(L, 2)) return fail("blit.command: what it does is a command line (a string) or a function");
        App::ScriptUi& s = ui(L);
        int fn = LUA_NOREF;
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            fn = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        ScriptUi::Command c;
        c.name = std::string(name);
        c.fn = fn;
        if (is_str(L, 2)) c.ex = std::string(str_at(L, 2));
        c.desc = field_str(L, 3, "desc");
        if (field(L, 3, "nargs") == LUA_TNUMBER || lua_type(L, -1) == LUA_TSTRING) c.nargs = std::string(str_at(L, -1));
        lua_pop(L, 1);
        c.bang = field_bool(L, 3, "bang", false);
        c.range = field_bool(L, 3, "range", false);
        c.title = field_str(L, 3, "title");
        c.owner = owner(L);
        // (A title blit's own command has: the plugin's said apart, and why,
        // rather than one of the two run without a word.)
        if (!c.title.empty() && app(L).command_builtin(c.title)) {
            const std::string was = c.title;
            c.title += " (" + (c.owner.empty() ? std::string("plugin") : c.owner) + ")";
            app(L).notify("blit.command: \"" + was + "\" is blit's own command's title: the plugin's is \"" + c.title + "\"", 1);
        }
        for (ScriptUi::Command& have : s.commands)
            if (have.name == c.name) {
                s.unref(have.fn);
                have = std::move(c);
                return 0;
            }
        s.commands.push_back(std::move(c));
        return 0;
    }

    // A picker's preview given later: done(what), as its function would have
    // given it (dropped when another row has been chosen since).
    static int preview_done(lua_State* L) {
        app(L).script_preview_done(static_cast<u64>(lua_tointeger(L, lua_upvalueindex(1))), L, 1);
        return 0;
    }

    // c.plain(text): text as a snippet's body, with nothing in it a stop or a variable.
    static int snippet_plain(lua_State* L) {
        if (!is_str(L, 1) && lua_type(L, 1) != LUA_TNUMBER) return fail("plain: text is wanted");
        std::string out;
        for (const char c : str_at(L, 1)) {
            if (c == '$' || c == '}' || c == '\\') out += '\\';
            out += c;
        }
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }

    // blit.snippet(trigger, body, {lang = "cpp" or {"c", "cpp"}, desc = "...", fill = {[n] = function(c) ... end}}),
    // where body is text, or a function that gives it.
    static int snippet(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.snippet: a trigger is wanted (the word Tab puts it in after)");
        if (!is_str(L, 2) && !lua_isfunction(L, 2)) return fail("blit.snippet: its body is wanted, as a string ($1, ${2:default}, $0 ...) or a function that gives one");
        if (const int t = field(L, 3, "fill"); t != LUA_TNIL) {
            if (t != LUA_TTABLE) return fail("blit.snippet: fill is a table of functions, by the number of the stop each fills in");
            for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) {
                i64 stop = -1;
                if (lua_type(L, -2) != LUA_TNUMBER || !int_at(L, -2, &stop) || stop < 0 || stop > 0xffff || !lua_isfunction(L, -1))
                    return fail("blit.snippet: fill is a table of functions, by the number of the stop each fills in");
            }
        }
        lua_pop(L, 1);
        ScriptUi::OwnSnippet s;
        s.trigger = std::string(str_at(L, 1));
        for (const char c : s.trigger)
            if (c == ' ' || c == '\t' || c == '\n') return fail("blit.snippet: a trigger has no blanks in it");
        if (is_str(L, 2)) s.body = std::string(str_at(L, 2));
        s.desc = field_str(L, 3, "desc");
        s.owner = owner(L);
        if (field(L, 3, "lang") == LUA_TSTRING) {
            s.langs.emplace_back(str_at(L, -1));
        } else if (lua_istable(L, -1)) {
            for (lua_Integer i = 1; lua_rawgeti(L, -1, i) == LUA_TSTRING; ++i) {
                s.langs.emplace_back(str_at(L, -1));
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        App::ScriptUi& u = ui(L);
        s.id = ++u.snippet_ids;
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            s.body_fn = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        if (field(L, 3, "fill") == LUA_TTABLE)
            for (lua_pushnil(L); lua_next(L, -2);) {
                const u32 stop = static_cast<u32>(lua_tointeger(L, -2));
                s.fills.emplace_back(stop, luaL_ref(L, LUA_REGISTRYINDEX));  // (the value taken: the key is left for lua_next)
            }
        lua_pop(L, 1);
        for (ScriptUi::OwnSnippet& have : u.snippets)
            if (have.trigger == s.trigger && have.langs == s.langs) {
                u.snippet_unref(have);
                have = std::move(s);
                return 0;
            }
        u.snippets.push_back(std::move(s));
        return 0;
    }

    // blit.postfix(name, body, {lang = "cpp" or {"c", "cpp"}, desc = "...", takes = "value", "statement" or "whole"})
    static int postfix(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.postfix: a name is wanted (the word typed after the dot)");
        if (!is_str(L, 2)) return fail("blit.postfix: its body is wanted, as a string ($EXPR is the expression before the dot)");
        ScriptUi::OwnPostfix p;
        p.what.name = std::string(str_at(L, 1));
        for (const char c : p.what.name)
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') return fail("blit.postfix: a name is letters, digits and _");
        p.what.body = std::string(str_at(L, 2));
        p.what.desc = field_str(L, 3, "desc");
        const std::string takes = field_str(L, 3, "takes");
        if (takes == "statement") p.what.takes = PostfixTemplate::kStatement;
        else if (takes == "whole") p.what.takes = PostfixTemplate::kWhole;
        else if (!takes.empty() && takes != "value") return fail("blit.postfix: takes is \"value\", \"statement\" or \"whole\"");
        p.owner = owner(L);
        if (field(L, 3, "lang") == LUA_TSTRING) {
            p.what.langs = " " + std::string(str_at(L, -1)) + " ";
        } else if (lua_istable(L, -1)) {
            for (lua_Integer i = 1; lua_rawgeti(L, -1, i) == LUA_TSTRING; ++i) {
                p.what.langs += " " + std::string(str_at(L, -1)) + " ";
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        App::ScriptUi& u = ui(L);
        for (ScriptUi::OwnPostfix& have : u.postfixes)
            if (have.what.name == p.what.name && have.what.langs == p.what.langs) {
                have = std::move(p);
                return 0;
            }
        u.postfixes.push_back(std::move(p));
        return 0;
    }

    static int delcommand(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.delcommand: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string_view name = str_at(L, 1);
        for (size_t i = 0; i < s.commands.size(); ++i)
            if (s.commands[i].name == name) {
                s.unref(s.commands[i].fn);
                s.commands.erase(s.commands.begin() + static_cast<std::ptrdiff_t>(i));
                return 0;
            }
        return 0;
    }

    // Events: blit._on(events, pattern, once, group, fn) -> id
    static int on(lua_State* L) {
        if (!is_str(L, 1) || !lua_isfunction(L, 5)) return fail("blit.on: an event's name and a function are wanted");
        u32 events = 0;
        const std::string_view names = str_at(L, 1);
        for (size_t at = 0; at <= names.size();) {
            const size_t comma = std::min(names.find(',', at), names.size());
            std::string_view one = names.substr(at, comma - at);
            while (!one.empty() && one.front() == ' ') one.remove_prefix(1);
            while (!one.empty() && one.back() == ' ') one.remove_suffix(1);
            if (!one.empty()) {
                const int e = event_of(one);
                if (e < 0) return fail("blit.on: unknown event \"%.*s\"", static_cast<int>(one.size()), one.data());
                events |= bit(static_cast<u32>(e));
            }
            at = comma + 1;
        }
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        lua_pushvalue(L, 5);
        ScriptUi::Handler h;
        h.fn = luaL_ref(L, LUA_REGISTRYINDEX);
        h.id = s.next_handler++;
        h.events = events;
        if (is_str(L, 2)) h.pattern = std::string(str_at(L, 2));
        h.once = lua_toboolean(L, 3);
        if (is_str(L, 4)) h.group = std::string(str_at(L, 4));
        h.owner = owner(L);
        const u64 id = h.id;
        s.handlers.push_back(std::move(h));
        a.script_mask();
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    // blit.off(id or group)
    static int off(lua_State* L) {
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        i64 id = 0;
        const bool by_id = lua_type(L, 1) == LUA_TNUMBER && int_at(L, 1, &id);
        // ("" is no group's name: it is what a handler in none has.)
        if (!by_id && (!is_str(L, 1) || str_at(L, 1).empty())) return fail("blit.off: a handler's number or a group's name is wanted");
        const std::string group = by_id ? std::string() : std::string(str_at(L, 1));
        for (size_t i = 0; i < s.handlers.size();) {
            if (by_id ? s.handlers[i].id == static_cast<u64>(id) : s.handlers[i].group == group) {
                s.unref(s.handlers[i].fn);
                s.handlers.erase(s.handlers.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        a.script_mask();
        return 0;
    }

    // blit.emit(name, data): the User event, now.
    static int emit(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.emit: a name is wanted");
        App& a = app(L);
        const std::string name(str_at(L, 1));
        a.script_fire(kEvUser, a.pane_->doc->id, a.pane_->doc->address(), name, lua_isnoneornil(L, 2) ? 0 : 2);
        return 0;
    }

    // Timers: blit._timer(ms, every_ms, fn) -> id
    static int timer(lua_State* L) {
        i64 ms = 0, every = 0;
        if (!opt_int(L, 1, 0, &ms) || !opt_int(L, 2, 0, &every) || !lua_isfunction(L, 3) || ms < 0 || every < 0)
            return fail("blit.defer: milliseconds (a whole number) and a function are wanted");
        App::ScriptUi& s = ui(L);
        lua_pushvalue(L, 3);
        ScriptUi::Timer t;
        t.fn = luaL_ref(L, LUA_REGISTRYINDEX);
        t.id = s.next_timer++;
        t.due = now_ns() + static_cast<u64>(ms) * 1'000'000;
        t.every = static_cast<u64>(every) * 1'000'000;
        t.owner = owner(L);
        const u64 id = t.id;
        s.timers.push_back(t);
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    static int stop(lua_State* L) {
        i64 id = 0;
        if (!int_at(L, 1, &id)) return fail("blit.stop: a timer's number is wanted");
        App::ScriptUi& s = ui(L);
        for (size_t i = 0; i < s.timers.size(); ++i)
            if (s.timers[i].id == static_cast<u64>(id)) {
                s.unref(s.timers[i].fn);
                s.timers.erase(s.timers.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        return 0;
    }

    // blit.system with {host = "NAME"}: run on that machine (a host as
    // ssh://NAME/… names it), by blit's agent there, cwd a folder there;
    // what it says comes back as a job's here does.
    static int system_there(lua_State* L, App& a, App::ScriptUi& s, const std::string& host, JobSpec job, i64 timeout_ms, ScriptUi::JobCalls calls) {
        EngineSpec spec;
        spec.host = host;
        spec.argv = std::move(job.argv);
        spec.cwd = std::move(job.cwd);
        spec.env = std::move(job.env);
        spec.input = std::move(job.input);
        const std::string program = spec.argv.front();
        if (!lua_isfunction(L, 3)) {  // waited for, here and now
            s.unref(calls.out);
            s.unref(calls.err);
            const u32 limit = static_cast<u32>(timeout_ms > 0 ? timeout_ms : static_cast<i64>(a.cfg_.script_timeout_ms));
            spec.timeout_ms = limit;
            auto out = std::make_shared<std::string>(), err = std::make_shared<std::string>();
            auto code = std::make_shared<int>(-1);
            auto why = std::make_shared<std::string>();
            auto late = std::make_shared<bool>(false);
            std::shared_ptr<Engine> e = Engine::run(
                std::move(spec), [out, err](std::string_view line, Engine::Stream st) { (st == Engine::kErr ? *err : *out).append(line).push_back('\n'); },
                [code, why, late](const EngineExit& x) {
                    *code = x.started ? x.code : -1;
                    *why = x.error;
                    *late = x.timed_out;
                });
            while (!e->wait(5)) {
                if (s.deadline && now_ns() > s.deadline) {
                    e->cancel();
                    e->wait(-1);
                    return fail("blit.system: %s did not finish in time (it was stopped)", program.c_str());
                }
            }
            if (*late) return fail("blit.system: %s did not finish in time (it was stopped)", program.c_str());
            if (*code < 0 && !why->empty()) err->append(*why).push_back('\n');
            a.script_system_done(calls.owner, program, calls.show, *code, *out, *err);
            lua_createtable(L, 0, 3);
            lua_pushinteger(L, *code);
            lua_setfield(L, -2, "code");
            lua_pushlstring(L, out->data(), out->size());
            lua_setfield(L, -2, "stdout");
            lua_pushlstring(L, err->data(), err->size());
            lua_setfield(L, -2, "stderr");
            return 1;
        }
        lua_pushvalue(L, 3);
        calls.exit = luaL_ref(L, LUA_REGISTRYINDEX);
        const u64 id = s.next_there++;
        calls.asked = app(L).user_asked_;
        s.job_calls[id] = calls;
        if (timeout_ms > 0) spec.timeout_ms = static_cast<u32>(timeout_ms);
        const bool stream_out = calls.out != LUA_NOREF, stream_err = calls.err != LUA_NOREF;
        auto held = std::make_shared<JobEvent>();  // (what is not streamed, for the end)
        App::ScriptUi* ui = &s;  // (its runs end before it goes: script_stop lets go of them)
        const auto put = [ui](JobEvent e) {
            {
                std::lock_guard lock(ui->there_mu);
                ui->there_events.push_back(std::move(e));
            }
            ui->there_said = true;
            post_wake(Wake::kScript);
        };
        s.there_runs[id] = Engine::run(
            std::move(spec),
            [id, held, stream_out, stream_err, put](std::string_view line, Engine::Stream st) {
                const bool err = st == Engine::kErr;
                if (err ? stream_err : stream_out) {
                    JobEvent e;
                    e.id = id;
                    e.kind = err ? JobEvent::kErr : JobEvent::kOut;
                    e.out = std::string(line) + "\n";
                    put(std::move(e));
                } else {
                    (err ? held->err : held->out).append(line).push_back('\n');
                }
            },
            [id, held, put](const EngineExit& x) {
                JobEvent e = std::move(*held);
                e.id = id;
                e.kind = JobEvent::kExit;
                e.code = x.started ? x.code : -1;
                if (!x.started && !x.error.empty()) e.err += x.error + "\n";
                put(std::move(e));
            });
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    // Programs: blit.system(argv, opts, on_exit). With on_exit: the job's
    // number, and on_exit({code, stdout, stderr}) when it is done. Without:
    // it is waited for, and that table returned.
    // blit.machine([{host = "box", most = 5}]): one look at this machine,
    // or another (its agent's kSample): CPU since the look before, memory,
    // swap, load, and the processes using most CPU and memory.
    static void push_procs(lua_State* L, const std::vector<MachineProc>& v) {
        lua_createtable(L, static_cast<int>(v.size()), 0);
        for (size_t i = 0; i < v.size(); ++i) {
            const MachineProc& m = v[i];
            lua_createtable(L, 0, 5);
            lua_pushinteger(L, m.pid);
            lua_setfield(L, -2, "pid");
            lua_pushlstring(L, m.user.data(), m.user.size());
            lua_setfield(L, -2, "user");
            lua_pushlstring(L, m.command.data(), m.command.size());
            lua_setfield(L, -2, "command");
            lua_pushnumber(L, m.cpu);
            lua_setfield(L, -2, "cpu");
            lua_pushinteger(L, static_cast<lua_Integer>(m.rss));
            lua_setfield(L, -2, "rss");
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
    }

    // blit.memory(): what the scripts' Lua holds now, the most it has held,
    // and the most it may (script.memory_mb), in bytes; and what blit.buffer's
    // numbers take beside it (they count toward the most too).
    static int memory(lua_State* L) {
        const App::ScriptUi& s = ui(L);
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, static_cast<lua_Integer>(NumBuf::held()));
        lua_setfield(L, -2, "buffers");
        lua_pushinteger(L, static_cast<lua_Integer>(s.mem_used));
        lua_setfield(L, -2, "used");
        lua_pushinteger(L, static_cast<lua_Integer>(s.mem_peak));
        lua_setfield(L, -2, "peak");
        lua_pushinteger(L, static_cast<lua_Integer>(s.mem_limit));
        lua_setfield(L, -2, "limit");
        return 1;
    }

    static int machine(lua_State* L) {
        if (!lua_isnoneornil(L, 1) && !lua_istable(L, 1)) return fail("blit.machine: the options are a table");
        const std::string host = field_str(L, 1, "host");
        const i64 most = std::clamp<i64>(field_int(L, 1, "most", 5), 0, 1000);
        MachineSample m;
        std::string why;
        if (host.empty()) {
            if (!machine_sample(static_cast<u32>(most), &m, &why)) return fail("blit.machine: %s", why.c_str());
        } else {
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(remote_prefix(host) + "/", &there, kRemoteWaitMs);
            if (!r) return fail("blit.machine: %s", remote_error(remote_prefix(host) + "/").c_str());
            if (!r->sample(static_cast<u32>(most), &m, &why)) return fail("blit.machine: %s", why.c_str());
        }
        lua_createtable(L, 0, 8);
        lua_pushnumber(L, m.cpu);
        lua_setfield(L, -2, "cpu");
        lua_createtable(L, static_cast<int>(m.cores.size()), 0);
        for (size_t i = 0; i < m.cores.size(); ++i) {
            lua_pushnumber(L, m.cores[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        lua_setfield(L, -2, "cores");
        auto put = [&](const char* name, std::initializer_list<std::pair<const char*, u64>> kv) {
            lua_createtable(L, 0, static_cast<int>(kv.size()));
            for (const auto& [k, v] : kv) {
                lua_pushinteger(L, static_cast<lua_Integer>(v));
                lua_setfield(L, -2, k);
            }
            lua_setfield(L, -2, name);
        };
        put("memory", {{"total", m.mem_total}, {"used", m.mem_used}, {"cached", m.mem_cached}});
        put("swap", {{"total", m.swap_total}, {"used", m.swap_used}});
        lua_createtable(L, 3, 0);
        for (int i = 0; i < 3 && m.load[i] >= 0; ++i) {  // (none on Windows, which has no such figure)
            lua_pushnumber(L, m.load[i]);
            lua_rawseti(L, -2, i + 1);
        }
        lua_setfield(L, -2, "load");
        lua_pushinteger(L, m.procs);
        lua_setfield(L, -2, "procs");
        push_procs(L, m.by_cpu);
        lua_setfield(L, -2, "by_cpu");
        push_procs(L, m.by_mem);
        lua_setfield(L, -2, "by_mem");
        return 1;
    }

    static int system(lua_State* L) {
        if (!lua_istable(L, 1) || lua_rawlen(L, 1) == 0) return fail("blit.system: a list of the program and its arguments is wanted");
        if (!lua_isnoneornil(L, 2) && !lua_istable(L, 2)) return fail("blit.system: the options are a table");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        JobSpec spec;
        spec.argv = strings_at(L, 1);
        if (spec.argv.size() != lua_rawlen(L, 1)) return fail("blit.system: the program and its arguments are strings");
        // (A flasher, a probe, a build's flash step: only while the user has
        // armed hardware for scripts. os.execute and io.popen come here too.)
        if (const std::string tool = hardware_tool(spec.argv); !tool.empty() && !a.hardware_armed("run " + tool))
            return fail("blit.system: %s writes to hardware, and hardware is not armed for scripts (Arm hardware for scripts)", tool.c_str());
        spec.cwd = field_str(L, 2, "cwd");
        spec.input = field_str(L, 2, "stdin");
        if (field(L, 2, "env") == LUA_TTABLE) {
            lua_pushnil(L);
            while (lua_next(L, -2)) {
                if (lua_type(L, -2) == LUA_TSTRING && (lua_type(L, -1) == LUA_TSTRING || lua_type(L, -1) == LUA_TNUMBER)) {
                    std::string var(str_at(L, -2));
                    var += '=';
                    lua_pushvalue(L, -1);  // (a copy: tolstring on a number in place would upset lua_next)
                    var += str_at(L, -1);
                    lua_pop(L, 1);
                    spec.env.push_back(std::move(var));
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        const i64 timeout_ms = field_int(L, 2, "timeout", 0);
        const std::string program = spec.argv.front(), host = field_str(L, 2, "host");
        // (git in a folder not trusted, and what a program there has git do:
        // none of what its own .git/config and hooks name run, git.hpp.)
        git_guard_program(&spec.argv, &spec.env, host.empty() ? full_path(spec.cwd.empty() ? "." : spec.cwd) : remote_prefix(host) + (spec.cwd.starts_with('/') ? "" : "/") + spec.cwd);
        ScriptUi::JobCalls calls;
        calls.owner = owner(L);
        calls.program = program;
        calls.show = field_bool(L, 2, "show", false);
        if (field(L, 2, "stdout") == LUA_TFUNCTION) calls.out = luaL_ref(L, LUA_REGISTRYINDEX), spec.stream_out = true;
        else lua_pop(L, 1);
        if (field(L, 2, "stderr") == LUA_TFUNCTION) calls.err = luaL_ref(L, LUA_REGISTRYINDEX), spec.stream_err = true;
        else lua_pop(L, 1);
        if (!host.empty()) return system_there(L, a, s, host, std::move(spec), timeout_ms, calls);
        (void)programs(L);
        if (lua_isfunction(L, 3)) {
            lua_pushvalue(L, 3);
            calls.exit = luaL_ref(L, LUA_REGISTRYINDEX);
            const u64 id = s.jobs->start(std::move(spec));
            calls.asked = app(L).user_asked_;
            if (timeout_ms > 0) calls.until = now_ns() + static_cast<u64>(timeout_ms) * 1'000'000;
            s.job_calls[id] = calls;
            lua_pushinteger(L, static_cast<lua_Integer>(id));
            return 1;
        }
        if (s.task && L != s.L && s.sliced.contains(s.task)) {  // (os.execute and io.popen too)
            s.unref(calls.out);
            s.unref(calls.err);
            return fail("blit.system: what gives blit marks or a document cannot stop it to wait for %s: blit.async.system(argv) waits without", program.c_str());
        }
        // Waited for, here and now: no longer than it may, and what other
        // jobs say meanwhile is kept for later.
        s.unref(calls.out);
        s.unref(calls.err);
        spec.stream_out = spec.stream_err = false;
        // (One init.lua waits for, as blit starts: run now even so, with the
        // login shell's PATH taken first; the main thread, the only one that
        // sets blit's environment, waits for it meanwhile.)
        const bool early = !a.env_settled_;
#if !defined(_WIN32)
        if (early) adopt_login_path_finish();
#endif
        const u64 id = s.jobs->start(std::move(spec), early);
        const u64 limit = now_ns() + static_cast<u64>(timeout_ms > 0 ? timeout_ms : static_cast<i64>(a.cfg_.script_timeout_ms)) * 1'000'000;
        JobEvent done;
        bool finished = false;
        while (!finished) {
            for (JobEvent& e : s.jobs->take()) {
                if (e.id == id && e.kind == JobEvent::kExit) done = std::move(e), finished = true;
                else s.backlog.push_back(std::move(e));
            }
            if (finished) break;
            if (now_ns() > limit || (s.deadline && now_ns() > s.deadline)) {
                s.jobs->stop(id);
                return fail("blit.system: %s did not finish in time (it was stopped)", program.c_str());
            }
            SDL_Delay(1);
        }
        a.script_system_done(calls.owner, program, calls.show, done.code, done.out, done.err);
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, done.code);
        lua_setfield(L, -2, "code");
        lua_pushlstring(L, done.out.data(), done.out.size());
        lua_setfield(L, -2, "stdout");
        lua_pushlstring(L, done.err.data(), done.err.size());
        lua_setfield(L, -2, "stderr");
        return 1;
    }

    static int kill(lua_State* L) {
        i64 id = 0;
        if (!int_at(L, 1, &id)) return fail("blit.kill: a job's number is wanted");
        App::ScriptUi& s = ui(L);
        // (Another machine's: called off there; its end is told as one here is.)
        if (const auto there = s.there_runs.find(static_cast<u64>(id)); there != s.there_runs.end()) {
            there->second->cancel();
            lua_pushboolean(L, true);
            return 1;
        }
        lua_pushboolean(L, s.jobs && s.jobs->stop(static_cast<u64>(id)));
        return 1;
    }

    // Documents.
    static int buf(lua_State* L) {
        lua_pushinteger(L, static_cast<lua_Integer>(app(L).pane_->doc->id));
        return 1;
    }

    static int bufs(lua_State* L) {
        App& a = app(L);
        lua_newtable(L);
        int i = 0;
        for (Doc* d : a.open_docs()) {  // (each once, however many splits show it)
                lua_pushinteger(L, static_cast<lua_Integer>(d->id));
                lua_rawseti(L, -2, ++i);
            }
        return 1;
    }

    static int info(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.info: no such buffer");
        App& a = app(L);
        lua_createtable(L, 0, 8);
        lua_pushinteger(L, static_cast<lua_Integer>(d->id));
        lua_setfield(L, -2, "id");
        lua_pushlstring(L, d->address().data(), d->address().size());
        lua_setfield(L, -2, "path");
        const std::string name = d->title.empty() ? (d->ed.path.empty() ? std::string("untitled") : base_name(d->ed.path)) : d->title;
        lua_pushlstring(L, name.data(), name.size());
        lua_setfield(L, -2, "name");
        lua_pushboolean(L, d->ed.modified());
        lua_setfield(L, -2, "modified");
        lua_pushboolean(L, d->read_only);
        lua_setfield(L, -2, "readonly");
        lua_pushinteger(L, static_cast<lua_Integer>(text_lines(d->ed)));
        lua_setfield(L, -2, "lines");
        lua_pushinteger(L, static_cast<lua_Integer>(d->ed.buf.size()));
        lua_setfield(L, -2, "bytes");
        const std::string lang = a.doc_language(*d);
        lua_pushlstring(L, lang.data(), lang.size());
        lua_setfield(L, -2, "language");
        return 1;
    }

    // blit.lines(buf, first, last): the lines first to last (from 1, both in; -1 the last).
    static int lines(lua_State* L) {
        Doc* d = doc_at(L, 1);
        i64 first = 1, last = -1;
        if (!d) return fail("blit.lines: no such buffer");
        if (!opt_int(L, 2, 1, &first) || !opt_int(L, 3, -1, &last)) return fail("blit.lines: line numbers are whole numbers");
        const Editor& ed = d->ed;
        u64 l0, l1;
        if (!line_at(text_lines(ed), first, true, &l0) || !line_at(text_lines(ed), last, false, &l1)) {
            lua_newtable(L);  // (out of the text: nothing)
            return 1;
        }
        lua_createtable(L, l1 >= l0 ? static_cast<int>(std::min<u64>(l1 - l0 + 1, 1u << 20)) : 0, 0);
        std::string text;
        for (u64 l = l0; l <= l1 && l1 >= l0; ++l) {
            const u64 start = ed.buf.line_start(l);
            text = ed.buf.text(start, ed.line_end(l) - start);
            lua_pushlstring(L, text.data(), text.size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(l - l0 + 1));
        }
        return 1;
    }

    // blit.set_lines(buf, first, last, lines): lines first to last become
    // these; last = first - 1 puts them in before first.
    static int set_lines(lua_State* L) {
        Doc* d = doc_at(L, 1);
        i64 first = 0, last = 0;
        if (!d) return fail("blit.set_lines: no such buffer");
        if (!int_at(L, 2, &first) || !int_at(L, 3, &last)) return fail("blit.set_lines: line numbers are whole numbers");
        if (!lua_istable(L, 4)) return fail("blit.set_lines: the lines are a list of strings");
        if (d->read_only && !ui(L).doc_is_ours(d->id)) return fail("blit.set_lines: this buffer is for reading");
        App& a = app(L);
        Editor& ed = d->ed;
        const i64 count = text_lines(ed);
        if (first < 0) first = count + 1 + first;
        if (last < 0) last = count + 1 + last;
        if (first < 1 || first > count + 1 || last < first - 1 || last > count) return fail("blit.set_lines: lines %lld to %lld are not in a text of %lld lines", static_cast<long long>(first), static_cast<long long>(last), static_cast<long long>(count));
        // The lines joined by the text's own line break, straight from the
        // table (what is not a string or a number is passed over; a "\r" a
        // line of a CRLF text still ends in is part of its break).
        const std::string_view brk = ed.crlf() ? "\r\n" : "\n";
        std::string text;
        bool none = true;
        for (lua_Unsigned i = 1, n = lua_rawlen(L, 4); i <= n; ++i) {
            const int type = lua_rawgeti(L, 4, static_cast<lua_Integer>(i));
            if (type == LUA_TSTRING || type == LUA_TNUMBER) {
                size_t len = 0;
                const char* p = lua_tolstring(L, -1, &len);
                if (!none) text += brk;
                if (ed.crlf() && len && p[len - 1] == '\r') --len;
                text.append(p, len);
                none = false;
            }
            lua_pop(L, 1);
        }
        const u64 f0 = static_cast<u64>(first - 1);
        u64 start, end;
        if (last >= first) {  // lines replaced
            const u64 l1 = static_cast<u64>(last - 1);
            start = ed.buf.line_start(f0);
            if (l1 + 1 < ed.buf.line_count()) {
                end = ed.buf.line_start(l1 + 1);
                if (!none) text += brk;
            } else {
                end = ed.buf.size();
                if (none && f0 > 0) start = ed.line_end(f0 - 1);  // the last lines go, with the line break before them
            }
        } else if (f0 < ed.buf.line_count()) {  // put in before line `first`
            start = end = ed.buf.line_start(f0);
            if (none) return 0;
            text += brk;
        } else {  // after the last line
            start = end = ed.buf.size();
            if (none) return 0;
            text.insert(0, brk);
        }
        a.script_put(*d, start, end, text);
        return 0;
    }

    static int text(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.text: no such buffer");
        const std::string all = d->ed.buf.text(0, d->ed.buf.size());
        lua_pushlstring(L, all.data(), all.size());
        return 1;
    }

    // blit.insert(text): at the cursor, as if typed (over what is selected).
    static int insert(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.insert: text is wanted");
        App& a = app(L);
        if (a.pane_->doc->read_only && !ui(L).doc_is_ours(a.pane_->doc->id)) return fail("blit.insert: this buffer is for reading");
        a.script_group(*a.pane_->doc);
        a.pane_->doc->ed.insert(str_at(L, 1));
        a.scroll_to_cursor();
        a.dirty_ = true;
        return 0;
    }

    // blit.cursor(): line and column (both from 1; the column in bytes).
    static int cursor(lua_State* L) {
        const Editor& ed = app(L).pane_->doc->ed;
        const u64 at = ed.cursor(), line = ed.buf.line_of(at);
        lua_pushinteger(L, static_cast<lua_Integer>(line + 1));
        lua_pushinteger(L, static_cast<lua_Integer>(at - ed.buf.line_start(line) + 1));
        return 2;
    }

    static int set_cursor(lua_State* L) {
        i64 line = 0, col = 1;
        if (!int_at(L, 1, &line) || !opt_int(L, 2, 1, &col)) return fail("blit.set_cursor: a line and a column are wanted");
        App& a = app(L);
        Editor& ed = a.pane_->doc->ed;
        u64 l;
        if (!line_at(static_cast<i64>(ed.buf.line_count()), line, false, &l)) return fail("blit.set_cursor: there is no line %lld", static_cast<long long>(line));
        const u64 start = ed.buf.line_start(l), end = ed.line_end(l);
        u64 at = start + static_cast<u64>(std::max<i64>(col, 1) - 1);
        at = std::min(at, end);
        while (at > start && at < ed.buf.size() && ed.prev_char(ed.next_char(at)) != at) --at;  // (not inside a character)
        ed.move_to(at, false);
        if (a.cfg_.modal) a.vim_mouse();
        a.pane_->cache_rev = ~0ull;
        a.scroll_to_cursor();
        a.dirty_ = true;
        return 0;
    }

    // blit.selection(): what is selected, and where (line, column, line, column; the end left out), or nil.
    static int selection(lua_State* L) {
        App& a = app(L);
        const Editor& ed = a.pane_->doc->ed;
        u64 lo = ed.sel_min(), hi = ed.sel_max();
        if (!a.vim_selection(&lo, &hi) && lo == hi) {
            lua_pushnil(L);
            return 1;
        }
        const std::string text = ed.buf.text(lo, hi - lo);
        lua_pushlstring(L, text.data(), text.size());
        const u64 l0 = ed.buf.line_of(lo), l1 = ed.buf.line_of(hi);
        lua_pushinteger(L, static_cast<lua_Integer>(l0 + 1));
        lua_pushinteger(L, static_cast<lua_Integer>(lo - ed.buf.line_start(l0) + 1));
        lua_pushinteger(L, static_cast<lua_Integer>(l1 + 1));
        lua_pushinteger(L, static_cast<lua_Integer>(hi - ed.buf.line_start(l1) + 1));
        return 5;
    }

    static int open(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.open: a path is wanted");
        App& a = app(L);
        if (!a.font_) return later(L, 'o');
        if (script_address(str_at(L, 1))) {
            if (std::string why; !a.script_docs().open(std::string(str_at(L, 1)), &why)) return fail("blit.open: %s", why.c_str());
        } else {
            std::string path(str_at(L, 1));
            path = from_tilde(path);
            if (!path.empty() && path[0] != '/') {
                const std::string* root = a.panel_root();
                path = (root ? *root : a.default_workdir()) + "/" + path;
            }
            if (!a.open_path(path.c_str())) return fail("blit.open: cannot open %s", path.c_str());
        }
        lua_pushinteger(L, static_cast<lua_Integer>(a.pane_->doc->id));
        return 1;
    }

    static int save(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.save: no such buffer");
        App& a = app(L);
        Pane* where = nullptr;
        size_t at = 0;
        Pane* const was = a.pane_;
        const u64 front = was->doc->id;
        if (!a.find_doc(d->id, &where, &at)) return fail("blit.save: no such buffer");
        a.focus_pane(where);
        a.tab_show(at);
        a.save();
        if (Doc* back = a.find_doc(front, &where, &at)) {
            (void)back;
            a.focus_pane(where);
            a.tab_show(at);
        }
        return 0;
    }

    static int close(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.close: no such buffer");
        const bool force = lua_toboolean(L, 2);
        App& a = app(L);
        Pane* where = nullptr;
        size_t at = 0;
        if (!a.find_doc(d->id, &where, &at)) return 0;
        a.focus_pane(where);
        lua_pushboolean(L, a.tab_close(at, force));
        return 1;
    }

    static int workdir(lua_State* L) {
        App& a = app(L);
        const std::string* root = a.panel_root();
        const std::string dir = root ? *root : a.default_workdir();
        lua_pushlstring(L, dir.data(), dir.size());
        return 1;
    }

    static int set_workdir(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.set_workdir: a folder is wanted");
        App& a = app(L);
        const std::string dir = full_path(std::string(str_at(L, 1)));
        if (kind_of(dir) != std::string_view("dir")) return fail("blit.set_workdir: %s is not a folder", dir.c_str());
        a.panel_set_workdir(dir);
        return 0;
    }

    // Marks: blit.ns(name) -> number; blit.mark(buf, ns, line, col_start, col_end, opts); blit.clear_marks(buf, ns)
    static int ns(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.ns: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string_view name = str_at(L, 1);
        size_t i = 0;
        while (i < s.namespaces.size() && s.namespaces[i] != name) ++i;
        if (i == s.namespaces.size()) s.namespaces.emplace_back(name), s.ns_owners.push_back(owner(L));
        lua_pushinteger(L, static_cast<lua_Integer>(i + 1));
        return 1;
    }

    static int mark(lua_State* L) {
        Doc* d = doc_at(L, 1);
        i64 ns = 0, line = 0, c0 = 1, c1 = 0;
        if (!d) return fail("blit.mark: no such buffer");
        if (!int_at(L, 2, &ns) || !int_at(L, 3, &line) || !opt_int(L, 4, 1, &c0) || !opt_int(L, 5, 0, &c1)) return fail("blit.mark: buffer, namespace, line, first column, last column");
        if (!lua_isnoneornil(L, 6) && !lua_istable(L, 6)) return fail("blit.mark: the options are a table");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        u64 l;
        if (!line_at(static_cast<i64>(d->ed.buf.line_count()), line, false, &l)) return fail("blit.mark: there is no line %lld", static_cast<long long>(line));
        ScriptUi::Mark m;
        m.ns = static_cast<u32>(std::max<i64>(ns, 0));
        m.line = l;
        m.col0 = static_cast<u32>(std::clamp<i64>(c0, 1, 1 << 30) - 1);
        m.col1 = static_cast<u32>(std::clamp<i64>(c1, 0, 1 << 30));  // (the last column, from 1, is where the mark ends, left out from 0)
        if (std::string why; !mark_said(L, 6, c1 > 0, &m, &why)) return fail("blit.mark: %s", why.c_str());
        if (m.sign) ++s.marks_gen;
        if (!m.put.empty()) ++s.puts_gen;
        std::vector<ScriptUi::Mark>& all = s.marks[d->id];
        if (!all.empty() && all.back().line > m.line) s.marks_unsorted.insert(d->id);  // (put in order when they are next drawn)
        all.push_back(std::move(m));
        a.dirty_ = true;
        return 0;
    }

    static int clear_marks(lua_State* L) {
        Doc* d = doc_at(L, 1);
        i64 ns = 0;
        if (!d) return fail("blit.clear_marks: no such buffer");
        if (!opt_int(L, 2, 0, &ns)) return fail("blit.clear_marks: a namespace's number is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        auto it = s.marks.find(d->id);
        if (it == s.marks.end()) return 0;
        if (ns == 0) s.marks.erase(it);
        else std::erase_if(it->second, [&](const ScriptUi::Mark& m) { return m.ns == static_cast<u32>(ns); });
        ++s.marks_gen, ++s.puts_gen;
        a.dirty_ = true;
        return 0;
    }

    // Floating boxes: blit.ui.float(content, opts) -> id
    static bool content_at(lua_State* L, int i, std::vector<std::string>* out) {
        if (is_str(L, i)) *out = split_lines(str_at(L, i));
        else if (lua_istable(L, i)) *out = strings_at(L, i);
        else return false;
        return true;
    }

    static int float_open(lua_State* L) {
        std::vector<std::string> lines;
        if (!content_at(L, 1, &lines)) return fail("blit.ui.float: text, or a list of lines, is wanted");
        if (!lua_isnoneornil(L, 2) && !lua_istable(L, 2)) return fail("blit.ui.float: the options are a table");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        ScriptUi::Float f;
        f.id = s.next_float++;
        f.lines = std::move(lines);
        f.title = field_str(L, 2, "title");
        const std::string at = field_str(L, 2, "at", "cursor");
        f.at = at == "center" ? kAtCenter : at == "editor" ? kAtEditor : at == "top-right" ? kAtTopRight : at == "bottom-right" ? kAtBottomRight : kAtCursor;
        f.row = static_cast<int>(field_int(L, 2, "row", 0));
        f.col = static_cast<int>(field_int(L, 2, "col", 0));
        f.width = static_cast<u32>(std::clamp<i64>(field_int(L, 2, "width", 0), 0, 400));
        f.height = static_cast<u32>(std::clamp<i64>(field_int(L, 2, "height", 0), 0, 200));
        const std::string close = field_str(L, 2, "close", "esc");
        f.close = close == "move" ? kCloseMove : close == "never" ? kCloseNever : kCloseEsc;
        f.ink = ink_named(field_str(L, 2, "ink"));
        f.timeout_ns = static_cast<u64>(std::max<i64>(field_int(L, 2, "timeout", 0), 0)) * 1'000'000;
        f.doc = a.pane_->doc->id;
        f.cursor = a.pane_->doc->ed.cursor();
        f.owner = owner(L);
        const int id = f.id;
        s.floats.push_back(std::move(f));
        a.dirty_ = true;
        lua_pushinteger(L, id);
        return 1;
    }

    static int float_set(lua_State* L) {
        i64 id = 0;
        std::vector<std::string> lines;
        if (!int_at(L, 1, &id) || !content_at(L, 2, &lines)) return fail("blit.ui.set: a box's number and text are wanted");
        App& a = app(L);
        for (ScriptUi::Float& f : ui(L).floats)
            if (f.id == id) {
                f.lines = std::move(lines);
                f.dirty = true;
                a.dirty_ = true;
                lua_pushboolean(L, 1);
                return 1;
            }
        lua_pushboolean(L, 0);
        return 1;
    }

    static int float_close(lua_State* L) {
        i64 id = 0;
        if (!int_at(L, 1, &id)) return fail("blit.ui.close: a box's number is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        const size_t had = s.floats.size();
        std::erase_if(s.floats, [&](const ScriptUi::Float& f) { return f.id == id; });
        a.dirty_ = true;
        lua_pushboolean(L, s.floats.size() != had);
        return 1;
    }

    // blit._select(items, shown, prompt, fn, preview)
    static int select(lua_State* L) {
        if (!lua_istable(L, 1) || !lua_istable(L, 2) || !lua_isfunction(L, 4)) return fail("blit.ui.select: a list of items and a function are wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        std::vector<std::string> shown = strings_at(L, 2);
        const std::string prompt = is_str(L, 3) ? std::string(str_at(L, 3)) : std::string("Pick");
        a.find_pick(std::move(shown), prompt, false, {});  // (a pick that was open is answered "nothing" first)
        s.pick_unref();
        if (lua_isfunction(L, 5)) {
            lua_pushvalue(L, 5);
            s.pick_preview = luaL_ref(L, LUA_REGISTRYINDEX);
            a.find_preview_own();
        }
        lua_pushvalue(L, 4);
        s.pick_fn = luaL_ref(L, LUA_REGISTRYINDEX);
        s.pick_owner = owner(L);
        lua_pushvalue(L, 1);
        s.pick_items = luaL_ref(L, LUA_REGISTRYINDEX);
        return 0;
    }

    // blit._input(prompt, default, fn)
    static int input(lua_State* L) {
        if (!lua_isfunction(L, 3)) return fail("blit.ui.input: a function is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        const std::string prompt = is_str(L, 1) ? std::string(str_at(L, 1)) : std::string("Input");
        const std::string typed = is_str(L, 2) ? std::string(str_at(L, 2)) : std::string();
        a.find_pick({}, prompt, true, typed);
        s.pick_unref();
        lua_pushvalue(L, 3);
        s.pick_fn = luaL_ref(L, LUA_REGISTRYINDEX);
        s.pick_owner = owner(L);
        return 0;
    }

    static int status(lua_State* L) {
        App& a = app(L);
        if (lua_isnoneornil(L, 1)) a.script_status_.clear();
        else if (is_str(L, 1)) a.script_status_ = std::string(str_at(L, 1));
        else return fail("blit.ui.status: text is wanted");
        ui(L).status_owner = owner(L);
        a.dirty_ = true;
        return 0;
    }

    static int messages(lua_State* L) {
        const std::vector<std::string>& all = ui(L).messages;
        lua_createtable(L, static_cast<int>(all.size()), 0);
        for (size_t i = 0; i < all.size(); ++i) {
            lua_pushlstring(L, all[i].data(), all[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    static int reload(lua_State* L) {
        ui(L).reload = true;
        return 0;
    }

    // blit.has("feature") -> whether this blit has it: an API's table or function ("git", "lsp.request",
    // "diagnostics.set"), an event ("GitStatus"), or "version>=X.Y.Z".
    static int has(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.has: a feature's name is wanted");
        const std::string_view what = str_at(L, 1);
        if (what.starts_with("version>=")) {
            auto parts = [](std::string_view v) {
                std::array<long, 3> n{};
                for (size_t i = 0; i < 3 && !v.empty(); ++i) {
                    n[i] = std::strtol(std::string(v.substr(0, v.find('.'))).c_str(), nullptr, 10);
                    const size_t dot = v.find('.');
                    v = dot == std::string_view::npos ? std::string_view{} : v.substr(dot + 1);
                }
                return n;
            };
            lua_pushboolean(L, parts(App::version()) >= parts(what.substr(9)));
            return 1;
        }
        for (const char* e : script::kEventNames)
            if (what == e) return lua_pushboolean(L, true), 1;
        // (A name in the table blit: "ui", "ui.select", "lsp.request".)
        lua_rawgeti(L, LUA_REGISTRYINDEX, ui(L).api);
        std::string_view rest = what;
        while (!rest.empty() && lua_istable(L, -1)) {
            const size_t dot = rest.find('.');
            const std::string part(rest.substr(0, dot));
            lua_getfield(L, -1, part.c_str());
            lua_remove(L, -2);
            rest = dot == std::string_view::npos ? std::string_view{} : rest.substr(dot + 1);
        }
        lua_pushboolean(L, rest.empty() && !lua_isnil(L, -1));
        return 1;
    }
};


namespace {
using Api = ScriptApi::Area<CoreLua>;
}  // namespace

// (What other areas' functions call of this file's: luaapi.hpp.)
int ScriptApi::on_events(lua_State* L) { return Api::on_events(L); }
int script::preview_done(lua_State* L) { return api<Api::preview_done>(L); }
int script::snippet_plain(lua_State* L) { return api<Api::snippet_plain>(L); }
int ScriptApi::opt_put(lua_State* L, const std::string& key, int value, const std::string& where, int depth) { return Api::opt_put(L, key, value, where, depth); }

namespace script {

const luaL_Reg kTop[] = {
    {"notify", api<Api::notify>},       {"cmd", api<Api::cmd>}, {"run", api<Api::run_command>},              {"normal", api<Api::normal>},
    {"feed", api<Api::feed>},           {"mode", api<Api::mode>},            {"count", api<Api::count>},
    {"map", api<Api::map_keys>},        {"unmap", api<Api::unmap_keys>},     {"maps", api<Api::maps>},
    {"snippet", api<Api::snippet>},     {"postfix", api<Api::postfix>},     {"command", api<Api::command>},     {"delcommand", api<Api::delcommand>}, {"on", api<Api::on_events>},
    {"off", api<Api::off>},             {"group", api<Api::group>},          {"emit", api<Api::emit>},
    {"defer", api<Api::defer>},         {"every", api<Api::every>},          {"schedule", api<Api::schedule>},
    {"stop", api<Api::stop>},           {"system", api<Api::system>},        {"kill", api<Api::kill>},
    {"machine", api<Api::machine>},     {"memory", api<Api::memory>},
    {"buf", api<Api::buf>},             {"bufs", api<Api::bufs>},            {"info", api<Api::info>},
    {"lines", api<Api::lines>},         {"set_lines", api<Api::set_lines>},  {"text", api<Api::text>},
    {"insert", api<Api::insert>},       {"cursor", api<Api::cursor>},        {"set_cursor", api<Api::set_cursor>},
    {"selection", api<Api::selection>}, {"open", api<Api::open>},            {"save", api<Api::save>},
    {"close", api<Api::close>},         {"workdir", api<Api::workdir>},      {"set_workdir", api<Api::set_workdir>},
    {"ns", api<Api::ns>},               {"mark", api<Api::mark>},            {"clear_marks", api<Api::clear_marks>},
    {"messages", api<Api::messages>},   {"reload", api<Api::reload>},        {"inspect", api<Api::inspect>},
    {"split", api<Api::split>},         {"trim", api<Api::trim>},            {"plug", api<Api::plug>},
    {"has", api<Api::has>},             {"calc", api<Api::calc>},           {"clipboard_history", api<Api::clipboard_history>},
    {"plot", api<Api::plot>},
    {"_eval", api<Api::eval>},          {"_loads", api<Api::loads>},          {nullptr, nullptr}};
const luaL_Reg kUi[] = {{"float", api<Api::float_open>}, {"set", api<Api::float_set>},  {"close", api<Api::float_close>},
                        {"status", api<Api::status>},    {"select", api<Api::ui_select>}, {"input", api<Api::ui_input>},
                        {nullptr, nullptr}};

namespace {
const LuaDocs kUiDocs{
    "Boxes over the text, pickers and questions.",
    {
        {"float", R"lua(fun(content: string|string[], opts?: { title?: string, at?: "cursor"|"center"|"editor"|"top-right"|"bottom-right", row?: integer, col?: integer, width?: integer, height?: integer, close?: "esc"|"move"|"never", timeout?: integer, ink?: string }): integer)lua",
         R"lua(Shows a box of text and gives its number. `at = "editor"` places it by `row` and `col`, and `close` says what shuts it.)lua"},
        {"set", "fun(id: integer, content: string|string[])",
         "Puts other text in a box."},
        {"close", "fun(id: integer): boolean",
         "Shuts a box. False when it was not there."},
        {"status", "fun(text: string)",
         "Shows text on the right of the status bar, or of Vim's bottom line where the bar is off."},
        {"select", "fun(items: any[], opts: blit.SelectOptions|fun(item: any, i?: integer), fn?: fun(item: any, i?: integer))",
         "Offers a list in the box that finds things, and calls the function with the item chosen, or nil. `format` gives an item's text, and `preview` what to show of it ([A picker with a preview](plugins.md#a-picker-with-a-preview))."},
        {"input", "fun(opts: { prompt?: string, default?: string }|fun(text?: string), fn?: fun(text?: string))",
         "Asks for a line of text, and calls the function with it, or nil."},
    },
    R"lua(---@class blit.Preview
---@field text string?
---@field lines string[]?
---@field file string?
---@field line integer?
---@field filetype string?

---@class blit.SelectOptions
---@field prompt string?
---@field format (fun(item: any): string)? An item's text in the list.
---@field preview (fun(item: any, i: integer, done: fun(what?: string|string[]|blit.Preview)): string|string[]|blit.Preview|nil)? What to show beside the list of the item chosen: given back, or later to `done`.
)lua"};
const LuaDocs kTopDocs{
    "blit's own functions and values, in the table `blit`. Lines are numbered from 1 and -1 is the last; columns are bytes from 1; `buf` is a document's number, and 0 or nil is the one in front.",
    {
        {"opt", "blit.opt",
         "Every setting, read and set by its name: `blit.opt.font.size = 14`. [init.example.lua](../init.example.lua) lists them all with what each does."},
        {"keys", "table<string, string|string[]|false>",
         R"lua(A command's own keys, by its name in the command search: `blit.keys["Show Build"] = "<C-S-y>"`, a list for more than one, `false` for none. See [A command's own keys](plugins.md#a-commands-own-keys).)lua"},
        {"g", "table",
         "A table for values of your own, there for every script while blit runs."},
        {"gpu", "{ engines: table<string, string[]>, insns: table<string, string> }",
         "The GPU's tools on each machine (`engines.here` for this one), each the words its command starts with, and your own words for instructions the ISA tab shows (`insns`, by how their names start)."},
        {"version", "string",
         R"lua(blit's version, `"1.4.0"`.)lua"},
        {"lua_version", "string",
         R"lua(Lua's version, `"Lua 5.5.0"`.)lua"},
        {"config_dir", "string",
         "The folder init.lua is in."},
        {"data_dir", "string",
         "The folder blit keeps plugins and syntax grammars in."},
        {"notify", R"lua(fun(text: string, level?: "info"|"warn"|"error"))lua",
         "Shows a message at the bottom right, and keeps it for `:messages`."},
        {"messages", "fun(): string[]",
         "The last messages, as `:messages` shows them."},
        {"cmd", "fun(line: string)",
         "Runs a command line, as typed after `:`."},
        {"run", "fun(name: string): boolean",
         "Runs a command of the command search by its name (one it had before it was renamed too), or by the start of it. False when there is none."},
        {"normal", "fun(keys: string)",
         "Runs keys as Vim's own, with no mappings. An error when Vim's modes are off."},
        {"feed", "fun(keys: string, remap?: boolean)",
         "Takes keys as if they were typed; with `remap`, mappings apply to them."},
        {"mode", "fun(): string",
         R"lua(Vim's mode: `n`, `no` (an operator waits), `i`, `R`, `v`, `V`, `"\x16"` (a block) or `c`.)lua"},
        {"count", "fun(): integer",
         "The count typed before the mapping that is running."},
        {"map", "fun(modes: string, lhs: string, rhs: string|fun(), opts?: { desc?: string, remap?: boolean, context?: string, buffer?: boolean|integer })",
         R"lua(Maps keys to other keys or to a function, in the modes named (`n`, `i`, `v`, `x`, `o`, `c`; `""` for n, v and o). `context` is where it holds (`terminal`, `files`, `git`, a panel's id: [Keys in one place](plugins.md#keys-in-one-place-contexts)); `buffer` keeps it to one document, over everyone's, until that is shut.)lua"},
        {"unmap", "fun(modes: string, lhs: string, opts?: { context?: string, buffer?: boolean|integer })",
         "Takes a mapping away. A `context` or a `buffer` is given as it was to `blit.map`."},
        {"maps", "fun(): { mode: string, lhs: string, rhs: string, desc: string, context: string, plugin: string }[]",
         "Every mapping there is, and whose it is."},
        {"snippet", "fun(trigger: string, body: string|fun(c: blit.SnippetPlace): string?, opts?: { lang?: string|string[], desc?: string, fill?: table<integer, fun(c: blit.SnippetPlace): string?> })",
         "Adds a snippet: Tab after `trigger` puts `body` in, a text or a function that gives it. `lang` is a language or several (none: every one), and `fill` has functions that work out a stop's text ([Snippets that Lua fills in](plugins.md#snippets-that-lua-fills-in))."},
        {"postfix", R"lua(fun(name: string, body: string, opts?: { lang?: string|string[], desc?: string, takes?: "value"|"statement"|"whole" }))lua",
         "Adds a postfix template: `expr.name` becomes `body`, a snippet with `$EXPR` or `$OPERAND` in it. See [Postfix templates](code.md#postfix-templates)."},
        {"command", "fun(name: string, run: string|fun(args: { args: string, fargs: string[], bang: boolean, line1: integer, line2: integer }), opts?: { nargs?: string|integer, bang?: boolean, range?: boolean, desc?: string, title?: string })",
         "Adds a command, `:Name`, that runs a command line or a function. `nargs` is `0`, `1`, `?`, `+` or `*`; `title` is its name in the command search, which `blit.run` and the command menu find it by."},
        {"delcommand", "fun(name: string)",
         "Takes a script's `:Name` away."},
        {"on", "fun(events: string|string[], opts: { pattern?: string|string[], once?: boolean, group?: string }|fun(e: blit.Event), fn?: fun(e: blit.Event)): integer",
         "Calls a function when one of blit's events comes ([the events](plugins.md#scripts-and-plugins)). Its number is for `blit.off`."},
        {"off", "fun(which: integer|string)",
         "Takes away the handler with that number, or every handler of a group. `\"\"` is no group."},
        {"group", "fun(name: string): string",
         "Takes away the handlers of that group and gives its name back, so that a file run again does not add its handlers twice."},
        {"emit", "fun(name: string, data?: any)",
         "Sends the event `User` now, with `match` the name and `data` as it is given."},
        {"defer", "fun(ms: integer, fn: fun()): integer",
         "Calls a function once, after so many milliseconds. Its number is for `blit.stop`."},
        {"every", "fun(ms: integer, fn: fun()): integer",
         "Calls a function again and again, every so many milliseconds. Its number is for `blit.stop`."},
        {"schedule", "fun(fn: fun()): integer",
         "Calls a function as soon as what runs now is done."},
        {"stop", "fun(id: integer)",
         "Stops a timer of `blit.defer`, `blit.every` or `blit.schedule`."},
        {"system", "fun(argv: string[], opts?: { cwd?: string, stdin?: string, env?: table<string, string>, host?: string, timeout?: number, stdout?: fun(text: string), stderr?: fun(text: string), show?: boolean }, on_exit?: fun(r: { code: integer, stdout: string, stderr: string })): { code: integer, stdout: string, stderr: string }|integer",
         "Runs a program in the background and calls `on_exit` when it ends; its number is for `blit.kill`. Without `on_exit` it is waited for, and what it gave is returned. `host` runs it on another machine, by blit's agent there (a host as `ssh://HOST/` names it), `cwd` is a folder there or here, and `stdout` and `stderr` are called with the output as it comes. One that fails is kept for `:messages` (which plugin ran it, its code, its error output); with `show`, what any of them printed is, and a failure is shown too."},
        {"kill", "fun(id: integer): boolean",
         "Stops a program of `blit.system`, or a request of `blit.http`. False when it has ended."},
        {"machine", "fun(opts?: { host?: string, most?: integer }): table",
         "One look at this machine, or with `host` at another: `cpu` (percent of all its cores since the look before; the first look measures a tenth of a second), `cores` (each one's), `memory` and `swap` (`total` and `used`, and memory's `cached`, in bytes), `load` (1, 5 and 15 minutes), `procs` (how many), and `by_cpu` and `by_mem` (the `most` processes using most of each, 5 unless said: `pid`, `user`, `command`, `cpu`, `rss`)."},
        {"memory", "fun(): { used: integer, peak: integer, limit: integer, buffers: integer }",
         "What the scripts' Lua holds, in bytes: now, at its most, and the most it may (`blit.opt.script.memory_mb`). `buffers` is what `blit.buffer`'s numbers take beside `used`. See [Limits and hardware](plugins.md#limits-and-hardware)."},
        {"buf", "fun(): integer",
         "The number of the document in front."},
        {"bufs", "fun(): integer[]",
         "The numbers of every open document."},
        {"info", "fun(buf?: integer): { id: integer, path: string, name: string, language: string, lines: integer, bytes: integer, modified: boolean, readonly: boolean }",
         "What a document is: its file, its language, its size, and whether it has changes that are not saved."},
        {"lines", "fun(buf: integer?, first: integer, last: integer): string[]",
         "The lines `first` to `last`, both of them in."},
        {"set_lines", "fun(buf: integer?, first: integer, last: integer, lines: string[])",
         "Puts these lines in place of `first` to `last`. With `last = first - 1` they go in before `first`."},
        {"text", "fun(buf?: integer): string",
         "A document's whole text."},
        {"insert", "fun(text: string)",
         "Puts text in at the cursor as if typed, over what is selected."},
        {"cursor", "fun(): integer, integer",
         "The cursor's line and column."},
        {"set_cursor", "fun(line: integer, col?: integer)",
         "Moves the cursor, to the line's start unless a column is given."},
        {"selection", "fun(): string?, integer?, integer?, integer?, integer?",
         "The text selected and where it is (line, column, and the line and column after its end), or nil."},
        {"open", "fun(path: string): integer?",
         "Opens a file, or a script's document by its address (`lua://NAME/...`), and gives its number."},
        {"save", "fun(buf?: integer)",
         "Saves a document, as Cmd+S does."},
        {"close", "fun(buf?: integer, force?: boolean): boolean?",
         "Closes a document's tab. Unsaved changes are asked about first; with `force` they are thrown away."},
        {"workdir", "fun(): string",
         "The folder blit works in."},
        {"set_workdir", "fun(dir: string)",
         R"lua(Works in another folder, as "Open a folder" does.)lua"},
        {"ns", "fun(name: string): integer",
         "The number of a namespace, made when it is new: marks and problems belong to one, so that a script takes away only its own."},
        {"mark", "fun(buf: integer, ns: integer, line: integer, first?: integer, last?: integer, opts?: blit.MarkOptions)",
         "Marks columns `first` to `last` of a line. The options say how (`kind`), and add words after the line (`note`), text before the column (`inline`; the file does not change) or a sign in the gutter (`sign`; a click on it is the event `SignClick`). A note after a line longer than the split is wide is moved back to a cell after its text and cut at the edge."},
        {"clear_marks", "fun(buf: integer?, ns: integer)",
         "Takes away a namespace's marks in a document."},
        {"plot", "fun(of: blit.Buffer|{ x?: blit.Buffer|{ name?: string, start?: number, step?: number }, title?: string, markers?: boolean, doc?: integer }, opts?: { title?: string, markers?: boolean, doc?: integer }): integer",
         R"lua(Plots a buffer, or several (`{ {"name", buffer}, ..., x = ... }`), in a tab, and gives the tab's number; given back as `doc`, the plot is drawn there again. See [Buffers of numbers and plots](plugins.md#buffers-of-numbers-and-plots).)lua"},
        {"plug", "fun(spec: string|{ [1]: string, name?: string, rev?: string }): string",
         R"lua(Uses a plugin, `"owner/name"` on GitHub or a git URL, and gives its name; `:PlugInstall` fetches it. Two with one name are refused: `name` gives one of them its own.)lua"},
        {"reload", "fun()",
         "Runs init.lua and the plugins again from the start."},
        {"has", "fun(what: string): boolean",
         R"lua(Whether this blit has a table, a function or an event, or is new enough: `blit.has("lsp.request")`, `blit.has("GitStatus")`, `blit.has("version>=1.4")`.)lua"},
        {"inspect", "fun(value: any, depth?: integer): string",
         "A value as text, its tables written out."},
        {"split", "fun(s: string, sep: string, plain?: boolean): string[]",
         "The pieces of a text between each `sep`, a Lua pattern or, with `plain`, the text itself."},
        {"trim", "fun(s: string): string",
         "A text without the white space at either end."},
        {"calc", "fun(expr: string): number?, string?",
         "What the calculator makes of an expression, or nil and why it cannot. See [Numbers and the calculator](files.md#numbers-and-the-calculator)."},
        {"clipboard_history", "fun(): string[]",
         "What was copied and yanked, newest first."},
    },
    R"lua(---@class blit.Event
---@field event string
---@field buf integer
---@field file string
---@field match string
---@field data any

---@class blit.MarkOptions
---@field kind? "match"|"select"|"error"|"warning"|"info"|"hint"
---@field note? string
---@field note_ink? string
---@field sign? string
---@field sign_ink? string
---@field inline? string
---@field inline_ink? string

---@class blit.SnippetPlace
---@field buf integer
---@field file string
---@field filetype string
---@field line integer
---@field col integer
---@field selection string
---@field trigger string
---@field stop integer?
---@field text string?
---@field stops table<integer, string>?
---@field plain fun(text: string|number): string The text with nothing in it a stop or a variable.
)lua"};
}  // namespace

BLIT_LUA(ui, 100, kUi, kUiDocs)

// Lua of blit's own, run with the table `blit` once it is made.
const char* const kPrelude = R"lua(
local blit = ...
-- blit.profile{...}: blit.profile.add, called on the table itself.
setmetatable(blit.profile, { __call = function(_, spec) return blit.profile.add(spec) end })
-- A panel's menu: what its menu function gave, offered; the one chosen called with the row.
-- Items are {label, fn} or {label = , run = }.
function blit.panel._menu(items, row, i, id)
  blit.ui.select(items, { prompt = id, format = function(it) return it.label or it[1] end }, function(it)
    if it then (it.run or it[2])(row, i) end
  end)
end
-- A plugin's document: made, then its keys (only in it: {lhs, fn or keys, desc}).
function blit.doc.new(opts)
  opts = opts or {}
  local id = blit.doc._new(opts)
  for _, k in ipairs(opts.keys or {}) do
    blit.map(k.mode or "n", k[1], k[2], { buffer = id, desc = k[3] or k.desc })
  end
  return id
end
-- :PlugReload and :PlugUnload with no name: the plugins, to choose one of.
function blit.plugin._choose(what)
  local names = {}
  for _, p in ipairs(blit.plugin.list()) do
    if p.loaded then names[#names + 1] = p.name end
  end
  if #names == 0 then return blit.notify("No plugins are loaded") end
  blit.ui.select(names, { prompt = what == 1 and "Unload plugin" or "Reload plugin" }, function(name)
    if not name then return end
    if what == 1 then blit.plugin.unload(name) else blit.plugin.reload(name) end
  end)
end
-- os.execute and io.popen run their command as blit.system runs a program
-- waited for: no longer than a script may run (script.timeout_ms), stopped
-- past it, so that a hook running a slow command cannot freeze typing (Lua's
-- own wait for it as long as it takes, on the main thread). io.popen's
-- handle has the command's whole output to read, and its close says how the
-- command ended; one opened to write runs the command at its close, with
-- what was written as its input. io.read reads nothing: blit's own input is not a script's.
do
  local system, tmpfile, ioclose = blit.system, io.tmpfile, io.close
  local ended = setmetatable({}, { __mode = "k" })  -- (each handle to read: what its command gave)
  local function run(what, cmd, input)
    local ok, r = pcall(system, { "/bin/sh", "-c", cmd }, { stdin = input })
    if ok then return r end
    local m = tostring(r)
    if m:find("did not finish in time", 1, true) then m = what .. ": " .. cmd .. " did not finish in time (it was stopped)"
    elseif m:find("not armed for scripts", 1, true) then m = what .. ": " .. (m:match("blit%.system: (.*)") or m) end
    error(m, 3)
  end
  local function status(r)
    if r.code == 0 then return true, "exit", 0 end
    return nil, "exit", r.code
  end
  os.execute = function(cmd)
    if cmd == nil then return true end
    return status(run("os.execute", cmd))
  end
  io.popen = function(cmd, mode)
    if tostring(mode or "r"):sub(1, 1) == "w" then
      local parts, h = {}, {}
      function h:write(...)
        for i = 1, select("#", ...) do parts[#parts + 1] = tostring((select(i, ...))) end
        return self
      end
      function h:flush() return self end
      function h:setvbuf() return true end
      function h:close() return status(run("io.popen", cmd, table.concat(parts))) end
      return h
    end
    local r = run("io.popen", cmd)
    local f = tmpfile()
    f:write(r.stdout)
    f:seek("set")
    ended[f] = { code = r.code }
    return f
  end
  local file = getmetatable(io.stdout).__index
  local close = file.close
  local function closed(how, f, ...)
    local r = f ~= nil and ended[f]
    if not r then return how(f, ...) end
    ended[f] = nil
    how(f)
    return status(r)
  end
  file.close = function(f, ...) return closed(close, f, ...) end
  io.close = function(...)
    if select("#", ...) == 0 then return ioclose() end
    return closed(ioclose, ...)
  end
  pcall(io.input, "/dev/null")
end
-- What a project's .blit/init.lua loads is the project's too (its secrets and
-- storage are its folder's): each file is told of as it is loaded.
do
  local loads, dofile_, loadfile_, find = blit._loads, dofile, loadfile, package.searchers[2]
  blit._loads = nil
  dofile = function(...)
    if type((...)) == "string" then loads((...)) end
    return dofile_(...)
  end
  loadfile = function(...)
    if type((...)) == "string" then loads((...)) end
    return loadfile_(...)
  end
  package.searchers[2] = function(name)
    local f, path = find(name)
    if type(f) == "function" and type(path) == "string" then loads(path) end
    return f, path
  end
end
)lua";

// Lua's own io.open and io.output, kept: a script's file opened to write is
// looked at first (open_api), so that a device (/dev/ttyUSB0) is written
// only while hardware is armed for scripts.
namespace {
lua_CFunction g_io_open = nullptr, g_io_output = nullptr;

// Whether io.open's or io.output's file is a device a script may not write
// to now; if so, why is on the stack. No C++ is alive once it returns, so
// the error raised then jumps over none; inside, it counts as blit's own
// function (g_in_api), so no memory is refused while its strings are alive.
bool io_refused(lua_State* L, bool output) {
    bool refused = false;
    {
        ++script::g_in_api;
        if (lua_type(L, 1) == LUA_TSTRING) {
            const char* mode = output ? "w" : lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "r";
            if (std::strpbrk(mode, "wa+")) {
                const std::string path = lua_tostring(L, 1);
                if (!ScriptApi::hardware_write_ok(L, path)) {
                    std::snprintf(script::g_err, sizeof script::g_err, "%s: %s is a device, and hardware is not armed for scripts (Arm hardware for scripts)", output ? "io.output" : "io.open",
                                  path.c_str());
                    refused = true;
                }
            }
        }
        --script::g_in_api;
    }
    if (refused) {  // (where in the script, as api<>'s errors say)
        luaL_where(L, 1);
        lua_pushstring(L, script::g_err);
        lua_concat(L, 2);
    }
    return refused;
}

int io_open_checked(lua_State* L) {
    if (io_refused(L, false)) return lua_error(L);
    return g_io_open(L);
}

int io_output_checked(lua_State* L) {
    if (io_refused(L, true)) return lua_error(L);
    return g_io_output(L);
}
}  // namespace

void open_api(lua_State* L) {
    if (lua_getglobal(L, "io") == LUA_TTABLE) {
        lua_getfield(L, -1, "open");
        if (lua_CFunction f = lua_tocfunction(L, -1); f && f != io_open_checked) g_io_open = f;
        lua_pop(L, 1);
        lua_getfield(L, -1, "output");
        if (lua_CFunction f = lua_tocfunction(L, -1); f && f != io_output_checked) g_io_output = f;
        lua_pop(L, 1);
        if (g_io_open) {
            lua_pushcfunction(L, io_open_checked);
            lua_setfield(L, -2, "open");
        }
        if (g_io_output) {
            lua_pushcfunction(L, io_output_checked);
            lua_setfield(L, -2, "output");
        }
    }
    lua_pop(L, 1);
    Api::open_table(L);
}

void count_hook(lua_State* L, lua_Debug* ar) { Api::hook(L, ar); }
void hook_set(lua_State* L) { Api::hook_set(L); }
void push_json_text(lua_State* L, std::string text) {
    json::Doc doc;
    if (doc.parse(std::move(text))) ScriptApi::push_json(L, doc.root());
    else lua_pushnil(L);
}

}  // namespace script

}  // namespace blit

namespace blit {

namespace {
// What a function does, for a hover: a link's words without its address, which is the manual's.
std::string said_plainly(std::string_view md) {
    std::string out;
    for (size_t at = 0; at < md.size();) {
        const size_t open = md.find('[', at), mid = open == std::string_view::npos ? open : md.find("](", open), end = mid == std::string_view::npos ? mid : md.find(')', mid);
        if (end == std::string_view::npos) return out.append(md.substr(at));
        if (md.substr(open + 1, mid - open - 1).find('[') != std::string_view::npos) {  // (a bracket of the words')
            out.append(md.substr(at, open + 1 - at));
            at = open + 1;
            continue;
        }
        out.append(md.substr(at, open - at)).append(md.substr(open + 1, mid - open - 1));
        at = end + 1;
    }
    return out;
}
}  // namespace

const LuaDocs& lua_top_docs() { return script::kTopDocs; }

// blit's Lua API as lua-language-server reads a library ("---@meta"): each
// of blit's functions, and every setting of blit.opt with its type and the
// template's words for it. Written beside the cache for init.lua's and the
// plugins' server (applsp.cpp), so that `blit` is known and its settings
// complete, and a misspelt one is flagged as it is typed.
std::string lua_meta_text() {
    std::string out =
        "---@meta\n"
        "-- blit's Lua API, written by blit for lua-language-server (init.lua and plugins).\n"
        "-- It is made again each time blit starts that server: edits here are lost.\n\n";
    // The sections, and in each its settings (as Config's defaults have them).
    std::map<std::string, std::vector<std::string>> sections;  // "editor" -> {"tab_width", ...}; "" the top's
    std::set<std::string> section_names;
    for (const char* k : config_keys()) {
        const std::string_view key(k);
        const size_t dot = key.rfind('.');
        const std::string sec = dot == std::string_view::npos ? std::string() : std::string(key.substr(0, dot));
        sections[sec].push_back(std::string(dot == std::string_view::npos ? key : key.substr(dot + 1)));
        for (size_t d = key.find('.'); d != std::string_view::npos; d = key.find('.', d + 1)) section_names.insert(std::string(key.substr(0, d)));
    }
    for (const auto& [o, type] : kOpenSections) {
        const size_t dot = o.rfind('.');
        if (dot != std::string_view::npos) section_names.insert(std::string(o.substr(0, dot)));
    }
    const Config defaults;
    auto class_of = [](const std::string& sec) { return sec.empty() ? std::string("blit.opt") : "blit.opt." + sec; };
    std::set<std::string> written;
    std::function<void(const std::string&)> write = [&](const std::string& sec) {
        if (!written.insert(sec).second) return;
        out += "---@class " + class_of(sec) + "\n";
        // (Its sections below it.)
        for (const std::string& s : section_names) {
            const std::string parent = s.rfind('.') == std::string::npos ? std::string() : s.substr(0, s.rfind('.'));
            if (parent == sec) out += "---@field " + s.substr(s.rfind('.') == std::string::npos ? 0 : s.rfind('.') + 1) + " " + class_of(s) + "\n";
        }
        for (const auto& [o, type] : kOpenSections) {
            const size_t dot = o.rfind('.');
            const std::string parent = dot == std::string_view::npos ? std::string() : std::string(o.substr(0, dot));
            if (parent == sec) out += "---@field " + std::string(dot == std::string_view::npos ? o : o.substr(dot + 1)) + " " + type + "\n";
        }
        if (const auto it = sections.find(sec); it != sections.end())
            for (const std::string& name : it->second) {
                const std::string key = sec.empty() ? name : sec + "." + name;
                const ConfigValue v = config_get(defaults, key);
                const char* type = v.kind == ConfigValue::kBool ? "boolean" : v.kind == ConfigValue::kNumber ? "number" : v.kind == ConfigValue::kList ? "string[]" : "string";
                std::string line = "---@field " + name + " " + type;
                if (const std::string_view a = setting_about(key); !a.empty()) line += " " + keys_as_here(a);
                out += line + "\n";
            }
        out += "\n";
        for (const std::string& s : section_names) {
            const std::string parent = s.rfind('.') == std::string::npos ? std::string() : s.substr(0, s.rfind('.'));
            if (parent == sec) write(s);
        }
    };
    write("");
    // The functions: blit.X, and the tables of them (blit.ui.X and the rest:
    // each area's, BLIT_LUA), as their LuaDocs have them.
    const std::vector<LuaTable> tables = LuaTable::sorted();
    auto fields = [&](const LuaDocs& docs) {
        for (const LuaDoc& d : docs.list)
            out += (d.name[0] ? std::string("---@field ") + d.name + " " + d.type + " " : std::string("---@overload ") + d.type + " ") + said_plainly(d.about) + "\n";
    };
    out += "---@class blit\n";
    for (const LuaTable& t : tables) out += std::string("---@field ") + t.name + " blit." + t.name + " " + said_plainly(t.docs->about) + "\n";
    fields(script::kTopDocs);
    out += "blit = {}\n\n";
    for (const LuaTable& t : tables) {
        out += std::string("---@class blit.") + t.name + "\n";
        fields(*t.docs);
        out += "\n";
    }
    for (const LuaTable& t : tables)
        if (t.docs->types[0]) out += std::string(t.docs->types) + "\n";
    out += std::string(script::kTopDocs.types) + "\n";
    return out;
}

}  // namespace blit

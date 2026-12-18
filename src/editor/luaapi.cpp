// The functions scripts call: the table `blit` and what is in it. How the
// scripts are run, and why nothing here lets Lua raise an error while one
// of its variables is alive, is in src/app/applua.cpp.
#include <SDL3/SDL.h>

#include "applua.hpp"
#include "appplugins.hpp"
#include "applsp.hpp"
#include "appgit.hpp"
#include "appclang.hpp"
#include "apptest.hpp"
#include "appshare.hpp"
#include "builds.hpp"
#include "calc.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "json.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>

#include "finder.hpp"
#include "loginpath.hpp"
#include "lsp.hpp"
#include "remote.hpp"
#include "sample.hpp"
#include "secret.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "vivadomsgs.hpp"
#include "wake.hpp"

namespace blit {

// ---------------------------------------------------------------- the API

namespace {
template <int (*F)(lua_State*)>
int api(lua_State* L);
int noop(lua_State*) { return 0; }
}  // namespace

struct ScriptApi {
    static App& app(lua_State* L) { return *app_of(L); }
    static App::ScriptUi& ui(lua_State* L) { return *app_of(L)->script_; }

    // Whose call this is: the plugin the first file of Lua on the stack is
    // from ("" for init.lua and the user's own files, and for :lua).
    static std::string owner(lua_State* L) {
        App::ScriptUi& s = ui(L);
        if (s.plugins.empty()) return {};
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "S", &ar);
            if (ar.source && ar.source[0] == '@') return s.owner_of_source(ar.source);
        }
        return {};
    }

    static void hook(lua_State* L, lua_Debug*) {
        App::ScriptUi& s = ui(L);
        if (s.deadline && now_ns() > s.deadline) {
            // From now on at every instruction (script_call puts the usual
            // count back): a pcall that catches this is left at its very next
            // instruction with the same error, and so on out to blit's own
            // call, however many pcalls the script has round its loop.
            lua_sethook(L, hook, LUA_MASKCOUNT, 1);
            {  // (named by the plugin whose Lua it was, the first on the stack; a block, so the string is gone before lua_error jumps)
                std::string who;
                lua_Debug at;
                for (int level = 0; who.empty() && !s.plugins.empty() && lua_getstack(L, level, &at); ++level)
                    if (lua_getinfo(L, "S", &at) && at.source && at.source[0] == '@') who = s.owner_of_source(at.source);
                if (!who.empty()) who = "the plugin " + who + " ";
                lua_Debug ar;
                if (lua_getstack(L, 0, &ar) && lua_getinfo(L, "Sl", &ar) && ar.currentline > 0)
                    lua_pushfstring(L, "%s:%d: stopped: %sran for longer than %s", ar.short_src, ar.currentline, who.empty() ? "a script " : who.c_str(), s.limit);
                else
                    lua_pushfstring(L, "stopped: %sran for longer than %s", who.empty() ? "a script " : who.c_str(), s.limit);
            }
            lua_error(L);
        }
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
        for (const std::string_view open : {"themes", "lsp.servers", "syntax.grammars", "syntax.styles", "format.programs", "remote.hosts", "remote.ports", "paths.map", "git.forges"})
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
        const std::string wrong = app(L).command_keys_set(title, none ? nullptr : &chords);
        if (!wrong.empty()) return fail("%s", wrong.c_str());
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
    // blit.ui.select(items, opts, fn), or (items, fn): opts are prompt and format.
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
        lua_rotate(L, 1, 4);
        lua_settop(L, 4);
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
        const std::pair<const char*, const luaL_Reg*> tables[] = {{"ui", kUi},           {"fs", kFs},           {"build", kBuild},   {"project", kProject},
                                                                   {"tests", kTests},     {"panel", kPanel},     {"toolbar", kToolbar}, {"status", kStatus},
                                                                   {"menu", kMenu},       {"theme", kTheme},     {"plugin", kPlugin},   {"tree", kTree},       {"doc", kDoc},
                                                                   {"complete", kComplete}, {"hover", kHover},   {"layout", kLayout}, {"quickfix", kQuickfix},
                                                                   {"secret", kSecret}, {"serial", kSerial}, {"debug", kDebug}, {"vivado", kVivado}, {"pane", kPane}, {"share", kShare},
                                                                   {"git", kGit}, {"lsp", kLsp}, {"diagnostics", kDiagnostics}};
        for (const auto& [name, funcs] : tables) {
            lua_newtable(L);
            luaL_setfuncs(L, funcs, 0);
            lua_setfield(L, -2, name);
        }
        lua_newtable(L);
        s.opt_sections = luaL_ref(L, LUA_REGISTRYINDEX);
        ScriptApi::push_section(L, "");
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
        lua_pushcfunction(L, api<ScriptApi::print>);
        lua_setglobal(L, "print");
        lua_getglobal(L, "os");
        lua_pushcfunction(L, api<ScriptApi::os_exit>);
        lua_setfield(L, -2, "exit");
        lua_pop(L, 1);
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
        ui(L).declared.push_back({name, url, rev});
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
    // blit.run(name): a command of the command search's, by its name (the
    // name whole, else the first that starts so). False: there is none.
    static int run_command(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.run: a command's name is wanted");
        App& a = app(L);
        if (!a.font_) return fail("blit.run: not until the window is up");
        const std::string_view name = str_at(L, 1);
        const std::vector<App::PaletteItem> items = a.palette_items();
        for (int pass = 0; pass < 2; ++pass)
            for (const App::PaletteItem& it : items)
                if (pass == 0 ? it.title == name : it.title.starts_with(name)) {
                    a.palette_run(it.id);
                    lua_pushboolean(L, 1);
                    return 1;
                }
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
        App::ScriptUi::Command c;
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
        for (App::ScriptUi::Command& have : s.commands)
            if (have.name == c.name) {
                s.unref(have.fn);
                have = std::move(c);
                return 0;
            }
        s.commands.push_back(std::move(c));
        return 0;
    }
    // blit.snippet(trigger, body, {lang = "cpp" or {"c", "cpp"}, desc = "..."})
    static int snippet(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.snippet: a trigger is wanted (the word Tab puts it in after)");
        if (!is_str(L, 2)) return fail("blit.snippet: its body is wanted, as a string ($1, ${2:default}, $0 ...)");
        App::ScriptUi::OwnSnippet s;
        s.trigger = std::string(str_at(L, 1));
        for (const char c : s.trigger)
            if (c == ' ' || c == '\t' || c == '\n') return fail("blit.snippet: a trigger has no blanks in it");
        s.body = std::string(str_at(L, 2));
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
        for (App::ScriptUi::OwnSnippet& have : u.snippets)
            if (have.trigger == s.trigger && have.langs == s.langs) {
                have = std::move(s);
                return 0;
            }
        u.snippets.push_back(std::move(s));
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
        App::ScriptUi::Handler h;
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
        if (!by_id && !is_str(L, 1)) return fail("blit.off: a handler's number or a group's name is wanted");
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
        a.script_fire(kEvUser, a.pane_->doc->id, a.pane_->doc->ed.path, name, lua_isnoneornil(L, 2) ? 0 : 2);
        return 0;
    }

    // Timers: blit._timer(ms, every_ms, fn) -> id
    static int timer(lua_State* L) {
        i64 ms = 0, every = 0;
        if (!opt_int(L, 1, 0, &ms) || !opt_int(L, 2, 0, &every) || !lua_isfunction(L, 3) || ms < 0 || every < 0)
            return fail("blit.defer: milliseconds (a whole number) and a function are wanted");
        App::ScriptUi& s = ui(L);
        lua_pushvalue(L, 3);
        App::ScriptUi::Timer t;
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
    static int system_there(lua_State* L, App& a, App::ScriptUi& s, const std::string& host, JobSpec job, i64 timeout_ms, App::ScriptUi::JobCalls calls) {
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
        for (int i = 0; i < 3; ++i) {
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
        const std::string program = spec.argv.front();
        App::ScriptUi::JobCalls calls;
        calls.owner = owner(L);
        calls.program = program;
        calls.show = field_bool(L, 2, "show", false);
        if (field(L, 2, "stdout") == LUA_TFUNCTION) calls.out = luaL_ref(L, LUA_REGISTRYINDEX), spec.stream_out = true;
        else lua_pop(L, 1);
        if (field(L, 2, "stderr") == LUA_TFUNCTION) calls.err = luaL_ref(L, LUA_REGISTRYINDEX), spec.stream_err = true;
        else lua_pop(L, 1);
        if (const std::string host = field_str(L, 2, "host"); !host.empty()) return system_there(L, a, s, host, std::move(spec), timeout_ms, calls);
        if (!s.jobs) {
            s.jobs = std::make_unique<Jobs>();
            s.jobs->set_notify([] {
                post_wake(Wake::kScript);
            });
            if (!a.env_settled_) s.jobs->hold();  // (init.lua's: started once blit's environment is set)
        }
        if (lua_isfunction(L, 3)) {
            lua_pushvalue(L, 3);
            calls.exit = luaL_ref(L, LUA_REGISTRYINDEX);
            const u64 id = s.jobs->start(std::move(spec));
            s.job_calls[id] = calls;
            lua_pushinteger(L, static_cast<lua_Integer>(id));
            return 1;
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
        lua_pushlstring(L, d->ed.path.data(), d->ed.path.size());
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
        // The lines joined, straight from the table (what is not a string or a number is passed over).
        std::string text;
        bool none = true;
        for (lua_Unsigned i = 1, n = lua_rawlen(L, 4); i <= n; ++i) {
            const int type = lua_rawgeti(L, 4, static_cast<lua_Integer>(i));
            if (type == LUA_TSTRING || type == LUA_TNUMBER) {
                size_t len = 0;
                const char* p = lua_tolstring(L, -1, &len);
                if (!none) text += '\n';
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
                if (!none) text += '\n';
            } else {
                end = ed.buf.size();
                if (none && f0 > 0) start -= 1;  // the last lines go, with the line break before them
            }
        } else if (f0 < ed.buf.line_count()) {  // put in before line `first`
            start = end = ed.buf.line_start(f0);
            if (none) return 0;
            text += '\n';
        } else {  // after the last line
            start = end = ed.buf.size();
            if (none) return 0;
            text = '\n' + text;
        }
        // Only what differs is changed: the bytes the old and the new have
        // in common at either end stay (and so do marks and the cursor in
        // them, and the change a language server is told of is small).
        std::string_view t = text;
        const u64 old_len = end - start;
        u64 same_front = 0;
        for (Buffer::Reader r = ed.buf.reader(start); same_front < old_len && same_front < t.size() && !r.at_end();) {
            const std::string_view c = r.chunk();
            const size_t k = static_cast<size_t>(std::min<u64>({c.size(), old_len - same_front, t.size() - same_front}));
            const size_t eq = static_cast<size_t>(std::mismatch(c.begin(), c.begin() + static_cast<std::ptrdiff_t>(k), t.begin() + static_cast<std::ptrdiff_t>(same_front)).first - c.begin());
            same_front += eq;
            if (eq < k) break;
            r.advance(static_cast<u32>(k));
        }
        u64 same_back = 0;
        char tail[4096];
        while (same_front + same_back < old_len && same_front + same_back < t.size()) {
            const u64 k = std::min<u64>({sizeof tail, old_len - same_front - same_back, t.size() - same_front - same_back});
            ed.buf.read(end - same_back - k, tail, k);
            u64 eq = 0;
            while (eq < k && tail[k - 1 - eq] == t[t.size() - 1 - same_back - eq]) ++eq;
            same_back += eq;
            if (eq < k) break;
        }
        if (same_front + same_back == old_len && same_front + same_back == t.size()) return 0;  // no change at all
        a.script_replace(*d, start + same_front, end - same_back, t.substr(same_front, t.size() - same_front - same_back));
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
        {
            std::string path(str_at(L, 1));
            if (path.starts_with("~/") && SDL_getenv("HOME")) path = std::string(SDL_getenv("HOME")) + path.substr(1);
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
    // Live sharing (appshare.cpp): blit.share.start([{port=, lan=, unix=, ssh=}])
    // -> the join string ("" while an ssh host is still to listen), or nil;
    // blit.share.join(join) -> true or false; blit.share.stop();
    // blit.share.follow([name]); blit.share.state() -> {role, join, host, peers, files}.
    static int share_start(lua_State* L) {
        App& a = app(L);
        ShareHow how;
        if (lua_istable(L, 1)) {
            lua_getfield(L, 1, "port");
            if (lua_isinteger(L, -1) && lua_tointeger(L, -1) > 0 && lua_tointeger(L, -1) < 65536) how.port = static_cast<u16>(lua_tointeger(L, -1));
            lua_getfield(L, 1, "lan");
            how.lan = lua_toboolean(L, -1);
            lua_getfield(L, 1, "unix");
            how.unix_socket = lua_toboolean(L, -1);
            lua_getfield(L, 1, "ssh");
            if (is_str(L, -1)) how.ssh = std::string(str_at(L, -1));
            lua_pop(L, 4);
        }
        if (!a.sharing().start(how)) {
            lua_pushnil(L);
            return 1;
        }
        const std::string j = a.sharing().join_string();
        lua_pushlstring(L, j.data(), j.size());
        return 1;
    }
    static int share_join(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.share.join: a join string is wanted");
        lua_pushboolean(L, app(L).sharing().join(std::string(str_at(L, 1))));
        return 1;
    }
    static int share_stop(lua_State* L) {
        app(L).sharing().stop();
        return 0;
    }
    static int share_follow(lua_State* L) {
        app(L).sharing().follow(is_str(L, 1) ? std::string(str_at(L, 1)) : std::string());
        return 0;
    }
    static int share_state(lua_State* L) {
        std::string role, join, host;
        std::vector<std::string> peers, files;
        app(L).sharing().state(&role, &join, &host, &peers, &files);
        lua_newtable(L);
        lua_pushlstring(L, role.data(), role.size());
        lua_setfield(L, -2, "role");
        lua_pushlstring(L, join.data(), join.size());
        lua_setfield(L, -2, "join");
        lua_pushlstring(L, host.data(), host.size());
        lua_setfield(L, -2, "host");
        for (const auto& [key, list] : {std::pair{"peers", &peers}, std::pair{"files", &files}}) {
            lua_newtable(L);
            for (size_t i = 0; i < list->size(); ++i) {
                lua_pushlstring(L, (*list)[i].data(), (*list)[i].size());
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            lua_setfield(L, -2, key);
        }
        return 1;
    }

    static int fs_list(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.list: a folder is wanted");
        const std::vector<DirEntry> all = list_dir(std::string(str_at(L, 1)));
        lua_createtable(L, static_cast<int>(all.size()), 0);
        for (size_t i = 0; i < all.size(); ++i) {
            lua_createtable(L, 0, 2);
            lua_pushlstring(L, all[i].name.data(), all[i].name.size());
            lua_setfield(L, -2, "name");
            lua_pushstring(L, all[i].dir ? "dir" : "file");
            lua_setfield(L, -2, "type");
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    // blit.secret.get(key) -> the secret, or nil (and why, where it could
    // not be asked); blit.secret.set(key, value) and blit.secret.delete(key)
    // -> true, or nil and why. Kept by the system (secret.hpp): the
    // keychain on macOS, the Secret Service elsewhere, under "blit".
    // The key a script's secret is kept under: a plugin's own ("plugin:NAME:
    // key"), a project's .blit/init.lua's own ("project:FOLDER:key"), so
    // that neither reads another's nor blit's (its saved ssh passwords); the
    // user's own init.lua's as it is, but not one of blit's own keys.
    static bool secret_key(lua_State* L, std::string* key) {
        const std::string who = owner(L);
        if (!who.empty()) return *key = "plugin:" + who + ":" + *key, true;
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "S", &ar);
            if (!ar.source || ar.source[0] != '@') continue;
            const std::string_view src = ar.source + 1;
            if (src.ends_with("/.blit/init.lua")) return *key = "project:" + std::string(src.substr(0, src.size() - 15)) + ":" + *key, true;
            break;
        }
        for (const char* own : {"ssh ", "askpass ", "plugin:", "project:"})
            if (key->starts_with(own)) return false;
        return true;
    }
    static int secret_get(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.secret.get: a key is wanted");
        std::string key(str_at(L, 1)), value, why;
        if (!secret_key(L, &key)) return fail("blit.secret.get: that key is blit's own");
        if (!::blit::secret_get(key, &value, &why)) {
            lua_pushnil(L);
            if (why.empty()) return 1;
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushlstring(L, value.data(), value.size());
        return 1;
    }
    static int secret_set(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.secret.set: a key and its secret are wanted");
        std::string key(str_at(L, 1)), why;
        if (!secret_key(L, &key)) return fail("blit.secret.set: that key is blit's own");
        if (!::blit::secret_set(key, std::string(str_at(L, 2)), &why)) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }
    static int secret_delete(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.secret.delete: a key is wanted");
        std::string key(str_at(L, 1)), why;
        if (!secret_key(L, &key)) return fail("blit.secret.delete: that key is blit's own");
        if (!::blit::secret_delete(key, &why)) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }
    // blit.fs.read(path [, most]) -> text, or nil and why; blit.fs.write(path, text) and
    // blit.fs.mkdir(path) -> true, or nil and why. (Another machine's paths too: ssh://host/...)
    static int fs_read(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.read: a path is wanted");
        i64 limit = 16 << 20;
        if (!opt_int(L, 2, limit, &limit)) return fail("blit.fs.read: the most to read is a whole number");
        const u64 most = static_cast<u64>(std::max<i64>(1, limit));
        const std::string path(str_at(L, 1));
        std::string text;
        if (!::blit::fs_read(path, &text, most)) {
            lua_pushnil(L);
            lua_pushstring(L, ("cannot read " + path).c_str());
            return 2;
        }
        lua_pushlstring(L, text.data(), text.size());
        return 1;
    }
    static int fs_write(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.fs.write: a path and the text are wanted");
        const std::string path(str_at(L, 1));
        std::string err;
        if (!::blit::fs_write(path, str_at(L, 2), &err)) {
            lua_pushnil(L);
            lua_pushstring(L, ("cannot write " + path + ": " + err).c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }
    static int fs_mkdir(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.mkdir: a path is wanted");
        const std::string path(str_at(L, 1));
        std::string err;
        if (!fs_mkdirs(path, &err)) {
            lua_pushnil(L);
            lua_pushstring(L, ("cannot make " + path + ": " + err).c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    // ------------------------------------------------ blit.build

    static void push_task(lua_State* L, const BuildTask& t) {
        lua_createtable(L, 0, 13);
        lua_pushlstring(L, t.system.data(), t.system.size());
        lua_setfield(L, -2, "system");
        lua_pushlstring(L, t.name.data(), t.name.size());
        lua_setfield(L, -2, "name");
        lua_pushlstring(L, t.cmd.data(), t.cmd.size());
        lua_setfield(L, -2, "cmd");
        lua_pushlstring(L, t.cwd.data(), t.cwd.size());
        lua_setfield(L, -2, "cwd");
        lua_pushboolean(L, t.def);
        lua_setfield(L, -2, "default");
        lua_pushlstring(L, t.kind.data(), t.kind.size());
        lua_setfield(L, -2, "kind");
        lua_pushboolean(L, t.lasting);
        lua_setfield(L, -2, "long");
        // (A run configuration's: what it runs, and how it is debugged; from another tool's files: foreign.)
        lua_pushlstring(L, t.program.data(), t.program.size());
        lua_setfield(L, -2, "program");
        lua_pushlstring(L, t.args.data(), t.args.size());
        lua_setfield(L, -2, "args");
        lua_pushlstring(L, t.debug.adapter.data(), t.debug.adapter.size());
        lua_setfield(L, -2, "adapter");
        lua_pushlstring(L, t.debug.request.data(), t.debug.request.size());
        lua_setfield(L, -2, "request");
        lua_pushlstring(L, t.before.data(), t.before.size());
        lua_setfield(L, -2, "before");
        lua_pushboolean(L, t.foreign);
        lua_setfield(L, -2, "foreign");
    }
    // blit.build.add(name, {detect = file(s) | function(root, files), tasks = list | function(root, files), first = bool})
    static int build_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.build.add: a name and a table are wanted");
        App::ScriptUi& s = ui(L);
        App::ScriptUi::BuildHook h;
        h.name = std::string(str_at(L, 1));
        const int dt = field(L, 2, "detect");
        if (dt == LUA_TFUNCTION) {
            h.detect = luaL_ref(L, LUA_REGISTRYINDEX);
        } else {
            if (dt == LUA_TSTRING) h.files.emplace_back(str_at(L, -1));
            else if (dt == LUA_TTABLE) h.files = strings_at(L, -1);
            lua_pop(L, 1);
        }
        const int tt = field(L, 2, "tasks");
        if (tt == LUA_TFUNCTION) {
            h.tasks_fn = luaL_ref(L, LUA_REGISTRYINDEX);
        } else {
            h.tasks = tasks_at(L, -1, h.name);
            lua_pop(L, 1);
        }
        h.first = field_bool(L, 2, "first", false);
        h.owner = owner(L);
        const char* wrong = h.detect == LUA_NOREF && h.files.empty() ? "blit.build.add: detect is a file's name, a list of them, or a function"
                            : h.tasks_fn == LUA_NOREF && h.tasks.empty() ? "blit.build.add: tasks is a list ({name =, cmd =} each) or a function"
                                                                         : nullptr;
        if (wrong) {
            s.unref(h.detect);
            s.unref(h.tasks_fn);
            return fail("%s", wrong);
        }
        std::erase(s.build_hidden, h.name);
        bool replaced = false;
        for (App::ScriptUi::BuildHook& have : s.build_hooks)
            if (have.name == h.name) {
                s.unref(have.detect);
                s.unref(have.tasks_fn);
                have = std::move(h);
                replaced = true;
                break;
            }
        if (!replaced) s.build_hooks.push_back(std::move(h));
        app(L).build_changed();
        return 0;
    }
    // blit.tests.add(name, {detect = file(s), contains = text, list = cmd, run = cmd, some = cmd, junit = file}): a test runner for the Tests tab (tests.hpp).
    static int tests_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.tests.add: a name and a table are wanted");
        App::ScriptUi& s = ui(L);
        TestRunner r;
        r.name = std::string(str_at(L, 1));
        const int dt = field(L, 2, "detect");
        if (dt == LUA_TSTRING) r.detect.emplace_back(str_at(L, -1));
        else if (dt == LUA_TTABLE) r.detect = strings_at(L, -1);
        lua_pop(L, 1);
        r.contains = field_str(L, 2, "contains");
        r.list = field_str(L, 2, "list");
        r.run = field_str(L, 2, "run");
        r.some = field_str(L, 2, "some");
        r.junit = field_str(L, 2, "junit");
        if (r.detect.empty()) return fail("blit.tests.add: detect is a file's name (or a glob), or a list of them");
        if (r.list.empty() || r.run.empty()) return fail("blit.tests.add: list and run are commands");
        if (r.junit.empty() && r.run.find("{junit}") == std::string::npos) return fail("blit.tests.add: run writes a JUnit report to {junit}, or junit names the one it writes");
        std::erase(s.test_hidden, r.name);
        std::erase_if(s.test_runners, [&](const TestRunner& have) { return have.name == r.name; });
        s.runner_owners[r.name] = owner(L);
        s.test_runners.push_back(std::move(r));
        app(L).testing().tests_changed();
        return 0;
    }
    // blit.pane.zoom(n) -> n: the split with the keyboard drawn n points
    // larger than the window's text (smaller, below 0; 0: the window's size
    // again); blit.pane.zoom() -> its zoom, unchanged.
    static int pane_zoom(lua_State* L) {
        App& a = app(L);
        if (!a.pane_) return fail("blit.pane.zoom: there is no split");
        if (!lua_isnoneornil(L, 1)) {
            i64 n = 0;
            if (!int_at(L, 1, &n)) return fail("blit.pane.zoom: a whole number of points is wanted (0: the window's size)");
            a.pane_zoom(*a.pane_, static_cast<int>(std::clamp<i64>(n, -1000, 1000)));
        }
        lua_pushinteger(L, a.pane_->zoom);
        return 1;
    }
    // blit.pane.get() -> {zoom = points more than the window's, size = its
    // points, cell = {w =, h =} in pixels}: the split with the keyboard.
    static int pane_get(lua_State* L) {
        App& a = app(L);
        if (!a.pane_) return fail("blit.pane.get: there is no split");
        const Font& f = a.pane_font(*a.pane_);
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, a.pane_->zoom);
        lua_setfield(L, -2, "zoom");
        lua_pushnumber(L, a.pane_->font ? a.pane_pt(*a.pane_) : a.pt_);
        lua_setfield(L, -2, "size");
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, f.cell_w());
        lua_setfield(L, -2, "w");
        lua_pushinteger(L, f.cell_h());
        lua_setfield(L, -2, "h");
        lua_setfield(L, -2, "cell");
        return 1;
    }
    // blit.vivado.explain(id, says, why): a Vivado message explained (vivadomsgs.hpp), or one of blit's said another way.
    static int vivado_explain(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2) || !is_str(L, 3)) return fail("blit.vivado.explain: an ID (\"Synth 8-327\"), what the message says, and what it means are wanted");
        vivado_message_add(std::string(str_at(L, 1)), std::string(str_at(L, 2)), std::string(str_at(L, 3)));
        return 0;
    }
    // blit.vivado.messages() -> {id = {says =, why =}} for every message explained.
    static int vivado_list(lua_State* L) {
        lua_newtable(L);
        for (const VivadoMessage& m : vivado_messages()) {
            lua_newtable(L);
            lua_pushstring(L, m.says);
            lua_setfield(L, -2, "says");
            lua_pushstring(L, m.why);
            lua_setfield(L, -2, "why");
            lua_setfield(L, -2, m.id);
        }
        return 1;
    }
    // blit.tests.remove(name): one of init.lua's, or a built-in runner, no longer looked for.
    static int tests_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.tests.remove: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        std::erase_if(s.test_runners, [&](const TestRunner& have) { return have.name == name; });
        if (std::ranges::find(s.test_hidden, name) == s.test_hidden.end()) s.test_hidden.push_back(name);
        app(L).testing().tests_changed();
        return 0;
    }
    // blit.tests.runners() -> the names of the runners looked for (besides CTest's, pytest's and sby's).
    static int tests_runners(lua_State* L) {
        lua_newtable(L);
        lua_Integer i = 0;
        for (const TestRunner& r : app(L).test_runners()) lua_pushlstring(L, r.name.data(), r.name.size()), lua_rawseti(L, -2, ++i);
        return 1;
    }
    // blit.build.remove(name): one of init.lua's, or a built-in system, no longer looked for.
    static int build_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.build.remove: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        for (size_t i = 0; i < s.build_hooks.size(); ++i)
            if (s.build_hooks[i].name == name) {
                s.unref(s.build_hooks[i].detect);
                s.unref(s.build_hooks[i].tasks_fn);
                s.build_hooks.erase(s.build_hooks.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        if (std::find(s.build_hidden.begin(), s.build_hidden.end(), name) == s.build_hidden.end()) s.build_hidden.push_back(name);
        app(L).build_changed();
        return 0;
    }
    // blit.build.systems() -> the names of the systems looked for.
    static int build_list_systems(lua_State* L) {
        App::ScriptUi& s = ui(L);
        lua_newtable(L);
        lua_Integer i = 0;
        for (const App::ScriptUi::BuildHook& h : s.build_hooks)
            if (h.first) lua_pushlstring(L, h.name.data(), h.name.size()), lua_rawseti(L, -2, ++i);
        for (const std::string& n : build_systems())
            if (std::find(s.build_hidden.begin(), s.build_hidden.end(), n) == s.build_hidden.end()) lua_pushlstring(L, n.data(), n.size()), lua_rawseti(L, -2, ++i);
        for (const App::ScriptUi::BuildHook& h : s.build_hooks)
            if (!h.first) lua_pushlstring(L, h.name.data(), h.name.size()), lua_rawseti(L, -2, ++i);
        return 1;
    }
    // blit.build.tasks() -> the Build tab's tasks ({system, name, cmd, cwd, default, kind, long, program, args, adapter, request, before, foreign} each).
    // blit.build.compile_command(path): the command a C or C++ file is
    // compiled with (from the compile database; a header's, through its
    // context): its words, with dir, source (the file it compiles) and
    // header; nil and why for none.
    static int build_compile_command(lua_State* L) {
        App& a = app(L);
        ClangFeature::CppCommand c;
        std::string why;
        if (!a.clang_tools().cpp_command(full_path(std::string(luaL_checkstring(L, 1))), &c, &why, true)) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_createtable(L, static_cast<int>(c.words.size()), 3);
        for (size_t i = 0; i < c.words.size(); ++i) {
            lua_pushstring(L, c.words[i].c_str());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        lua_pushstring(L, c.dir.c_str());
        lua_setfield(L, -2, "dir");
        lua_pushstring(L, c.source.c_str());
        lua_setfield(L, -2, "source");
        lua_pushboolean(L, c.header);
        lua_setfield(L, -2, "header");
        return 1;
    }
    static int build_list_tasks(lua_State* L) {
        const std::vector<BuildTask> tasks = app(L).builds().build_tasks();
        lua_createtable(L, static_cast<int>(tasks.size()), 0);
        for (size_t i = 0; i < tasks.size(); ++i) {
            push_task(L, tasks[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    // A pattern and its parts, from a table: {pattern =, file =, line =, col =,
    // severity =, message =, code =} (each part a capture's number; file and
    // severity may also be what every problem has: a file's name, "error"
    // or "warning").
    static bool pattern_at(lua_State* L, int t, BuildPattern* p, BuildMatcher* m, std::string* why) {
        if (field(L, t, "pattern") != LUA_TSTRING) {
            lua_pop(L, 1);
            return *why = "pattern is a Lua pattern", false;
        }
        std::string pattern(str_at(L, -1));
        lua_pop(L, 1);
        if (!build_pattern(std::move(pattern), p, why)) return *why = "its pattern is not one: " + *why, false;
        static const char* const kParts[] = {"file", "line", "col", "severity", "message", "code"};
        u8* const parts[] = {&p->file, &p->line, &p->col, &p->severity, &p->message, &p->code};
        for (size_t i = 0; i < std::size(kParts); ++i) {
            const int type = field(L, t, kParts[i]);
            i64 n = 0;
            if (type == LUA_TNUMBER && int_at(L, -1, &n) && n >= 1 && n <= p->captures) {
                *parts[i] = static_cast<u8>(n);
            } else if (type == LUA_TSTRING && m && i == 0) {
                m->file = std::string(str_at(L, -1));
            } else if (type == LUA_TSTRING && m && i == 3) {
                m->severity = build_severity(str_at(L, -1));
                if (!m->severity) *why = "severity is \"error\" or \"warning\", or a capture's number";
            } else if (type != LUA_TNIL) {
                *why = std::string(kParts[i]) + " is the number of one of its " + std::to_string(p->captures) + " captures" +
                       (m && (i == 0 || i == 3) ? std::string(i == 0 ? ", or a file's name" : ", or \"error\" or \"warning\"") : std::string());
            }
            lua_pop(L, 1);
            if (!why->empty()) return false;
        }
        return true;
    }
    // blit.build.matcher(name, {pattern =, file =, line =, col =, severity =, message =, code =, next = {...}})
    static int build_matcher(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.build.matcher: a name and a table are wanted");
        BuildMatcher m;
        m.name = std::string(str_at(L, 1));
        std::string why;
        bool ok = pattern_at(L, 2, &m.first, &m, &why);
        if (ok) {
            if (field(L, 2, "next") == LUA_TTABLE && !pattern_at(L, lua_gettop(L), &m.next, nullptr, &why)) ok = false, why = "next: " + why;
            lua_pop(L, 1);
        }
        if (ok && !m.first.file && !m.next.file && m.file.empty()) ok = false, why = "file is a capture's number, or a file's name";
        if (!ok) return fail("blit.build.matcher(\"%s\"): %s", m.name.c_str(), why.c_str());
        ui(L).matcher_owners[m.name] = owner(L);
        std::vector<BuildMatcher>& list = ui(L).build_matchers;
        const auto have = std::ranges::find_if(list, [&](const BuildMatcher& b) { return b.name == m.name; });
        if (have != list.end()) *have = std::move(m);
        else list.push_back(std::move(m));
        return 0;
    }
    // blit.serial.decoder(name, fn): a decoder of a serial port's bytes,
    // chosen with "Decode the port's frames...": fn(bytes) is given what has
    // come and not been used yet, and gives back its frames (a list: each a
    // string, or a table of named values) and how many bytes it used.
    static int serial_decoder(lua_State* L) {
        if (!is_str(L, 1) || !lua_isfunction(L, 2)) return fail("blit.serial.decoder: a name and a function are wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        lua_pushvalue(L, 2);
        const int fn = luaL_ref(L, LUA_REGISTRYINDEX);
        for (App::ScriptUi::SerialDecoder& d : s.serial_decoders)
            if (d.name == name) {
                s.unref(d.fn);
                d.fn = fn, d.owner = owner(L);
                return 0;
            }
        s.serial_decoders.push_back({name, fn, owner(L)});
        return 0;
    }
    // blit.serial.decoders(): their names.
    static int serial_decoders(lua_State* L) {
        lua_newtable(L);
        lua_Integer i = 0;
        for (const App::ScriptUi::SerialDecoder& d : ui(L).serial_decoders) {
            lua_pushlstring(L, d.name.data(), d.name.size());
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }
    // blit.debug.view(type, fn): a view of a debugged program's values of
    // that type, shown by "Show the value at the cursor in its own view":
    // fn(value) is given the value read whole (name, type, value, address,
    // members, and fields by name) and gives back a view: text, or a table
    // {kind = "table" | "plot" | "text" | "tree", ...}.
    static int debug_view(lua_State* L) {
        if (!is_str(L, 1) || !lua_isfunction(L, 2)) return fail("blit.debug.view: a type's name and a function are wanted");
        App::ScriptUi& s = ui(L);
        const std::string type(str_at(L, 1));
        lua_pushvalue(L, 2);
        const int fn = luaL_ref(L, LUA_REGISTRYINDEX);
        for (App::ScriptUi::DebugView& d : s.debug_views)
            if (d.type == type) {
                s.unref(d.fn);
                d.fn = fn, d.owner = owner(L);
                return 0;
            }
        s.debug_views.push_back({type, fn, owner(L)});
        return 0;
    }
    // blit.debug.views(): the types given views.
    static int debug_views(lua_State* L) {
        lua_newtable(L);
        lua_Integer i = 0;
        for (const App::ScriptUi::DebugView& d : ui(L).debug_views) {
            lua_pushlstring(L, d.type.data(), d.type.size());
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }
    // blit.build.run([name]): the task of that name ("Build", or "CMake: Build"), or the one the Run button runs.
    static int build_run(lua_State* L) {
        const std::string name = is_str(L, 1) ? std::string(str_at(L, 1)) : std::string();
        lua_pushboolean(L, app(L).builds().build_run_named(name, true));  // (a script's run is chosen, as Space chooses one)
        return 1;
    }

    // ------------------------------------------------ blit.project

    // blit.project.add(name, {description =, fields = {...}, create = function(dir, values), build =, test =})
    // (build and test: the commands it builds and tests with, put in the
    // project's .blit/tasks.json as its Build and Test tasks.)
    static int project_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.project.add: a name and a table are wanted");
        App::ScriptUi& s = ui(L);
        App::ScriptUi::ProjectHook h;
        h.name = std::string(str_at(L, 1));
        h.description = field_str(L, 2, "description");
        h.build = field_str(L, 2, "build");
        h.test = field_str(L, 2, "test");
        if (field(L, 2, "fields") == LUA_TTABLE) {
            const int t = lua_gettop(L);
            const lua_Unsigned n = lua_rawlen(L, t);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                if (lua_rawgeti(L, t, static_cast<lua_Integer>(i)) == LUA_TTABLE) {
                    ProjectField f;
                    f.key = field_str(L, -1, "key");
                    f.label = field_str(L, -1, "label", f.key);
                    const std::string kind = field_str(L, -1, "kind", "text");
                    f.kind = kind == "switch" || kind == "bool" ? ProjectField::kSwitch : kind == "choice" ? ProjectField::kChoice : ProjectField::kText;
                    if (field(L, -1, "choices") == LUA_TTABLE) f.choices = strings_at(L, -1);
                    lua_pop(L, 1);
                    const int dt = field(L, -1, "default");
                    if (dt == LUA_TBOOLEAN) f.def = lua_toboolean(L, -1) ? "true" : "false";
                    else if (dt == LUA_TSTRING || dt == LUA_TNUMBER) f.def = std::string(str_at(L, -1));
                    lua_pop(L, 1);
                    if (f.kind == ProjectField::kSwitch && f.def != "true") f.def = "false";
                    if (f.kind == ProjectField::kChoice && f.def.empty() && !f.choices.empty()) f.def = f.choices[0];
                    if (field(L, -1, "when") == LUA_TTABLE) {
                        lua_pushnil(L);
                        if (lua_next(L, -2)) {  // (its first pair: key = value, or key = {values})
                            if (lua_type(L, -2) == LUA_TSTRING) f.when_key = std::string(str_at(L, -2));
                            if (lua_type(L, -1) == LUA_TTABLE) f.when_values = strings_at(L, -1);
                            else if (lua_type(L, -1) == LUA_TBOOLEAN) f.when_values = {lua_toboolean(L, -1) ? "true" : "false"};
                            else if (lua_type(L, -1) == LUA_TSTRING) f.when_values = {std::string(str_at(L, -1))};
                            lua_pop(L, 2);
                        }
                    }
                    lua_pop(L, 1);
                    if (!f.key.empty() && (f.kind != ProjectField::kChoice || !f.choices.empty())) h.fields.push_back(std::move(f));
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        if (field(L, 2, "create") != LUA_TFUNCTION) {
            lua_pop(L, 1);
            return fail("blit.project.add: create = function(dir, values) is wanted");
        }
        h.create = luaL_ref(L, LUA_REGISTRYINDEX);
        h.owner = owner(L);
        std::erase(s.project_hidden, h.name);
        for (App::ScriptUi::ProjectHook& have : s.project_hooks)
            if (have.name == h.name) {
                s.unref(have.create);
                have = std::move(h);
                return 0;
            }
        s.project_hooks.push_back(std::move(h));
        return 0;
    }
    // blit.project.remove(name): one of init.lua's, or a built-in kind, no longer offered.
    static int project_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.project.remove: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        for (size_t i = 0; i < s.project_hooks.size(); ++i)
            if (s.project_hooks[i].name == name) {
                s.unref(s.project_hooks[i].create);
                s.project_hooks.erase(s.project_hooks.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        if (std::find(s.project_hidden.begin(), s.project_hidden.end(), name) == s.project_hidden.end()) s.project_hidden.push_back(name);
        return 0;
    }
    static int fs_exists(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.exists: a path is wanted");
        const char* k = kind_of(std::string(str_at(L, 1)));
        if (k) lua_pushstring(L, k);
        else lua_pushnil(L);
        return 1;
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
        App::ScriptUi::Mark m;
        m.ns = static_cast<u32>(std::max<i64>(ns, 0));
        m.line = l;
        m.col0 = static_cast<u32>(std::clamp<i64>(c0, 1, 1 << 30) - 1);
        m.col1 = static_cast<u32>(std::clamp<i64>(c1, 0, 1 << 30));  // (the last column, from 1, is where the mark ends, left out from 0)
        const std::string kind = field_str(L, 6, "kind", c1 > 0 ? "match" : "");
        m.kind = kind == "error" ? 1 : kind == "warning" || kind == "warn" ? 2 : kind == "info" ? 3 : kind == "hint" ? 4 : kind == "match" ? kDecoMatch : kind == "select" ? kDecoSelect : 0;
        m.note = field_str(L, 6, "note");
        m.note_ink = ink_named(field_str(L, 6, "note_ink", "muted"));
        if (!m.note_ink) m.note_ink = kInkMuted;
        if (!kind.empty() && !m.kind) return fail("blit.mark: unknown kind \"%s\" (match, select, error, warning, info, hint)", kind.c_str());
        if (const std::string sign = field_str(L, 6, "sign"); !sign.empty()) {
            m.sign = decode_utf8(reinterpret_cast<const u8*>(sign.data()), sign.size()).cp;
            const std::string ink = field_str(L, 6, "sign_ink", "accent");
            m.sign_ink = ink_style_named(ink).first;
            if (!m.sign_ink && ink != "text" && ink != "strong" && ink != "bold") return fail("blit.mark: unknown ink \"%s\"", ink.c_str());
            ++s.marks_gen;
        }
        std::vector<App::ScriptUi::Mark>& all = s.marks[d->id];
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
        else std::erase_if(it->second, [&](const App::ScriptUi::Mark& m) { return m.ns == static_cast<u32>(ns); });
        ++s.marks_gen;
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
        App::ScriptUi::Float f;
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
        for (App::ScriptUi::Float& f : ui(L).floats)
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
        std::erase_if(s.floats, [&](const App::ScriptUi::Float& f) { return f.id == id; });
        a.dirty_ = true;
        lua_pushboolean(L, s.floats.size() != had);
        return 1;
    }
    // blit._select(items, shown, prompt, fn)
    static int select(lua_State* L) {
        if (!lua_istable(L, 1) || !lua_istable(L, 2) || !lua_isfunction(L, 4)) return fail("blit.ui.select: a list of items and a function are wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        std::vector<std::string> shown = strings_at(L, 2);
        const std::string prompt = is_str(L, 3) ? std::string(str_at(L, 3)) : std::string("Pick");
        a.find_pick(std::move(shown), prompt, false, {});  // (a pick that was open is answered "nothing" first)
        s.unref(s.pick_fn);
        s.unref(s.pick_items);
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
        s.unref(s.pick_fn);
        s.unref(s.pick_items);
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
    static App::ScriptUi::Panel* panel_at(lua_State* L, int i, const char* what) {
        if (!is_str(L, i)) {
            fail("%s: a panel's id is wanted", what);
            return nullptr;
        }
        App::ScriptUi::Panel* p = ui(L).panel(str_at(L, i));
        if (!p) fail("%s: no panel \"%s\"", what, lua_tostring(L, i));
        return p;
    }
    static void panel_refs_gone(App::ScriptUi& s, App::ScriptUi::Panel& p) {
        for (int* r : {&p.render, &p.open, &p.select, &p.menu, &p.on_show, &p.on_hide, &p.rows_ref}) s.unref(*r);
        for (App::ScriptUi::Panel::Key& k : p.keys) s.unref(k.fn);
        for (App::ScriptUi::Panel::Action& a : p.actions) s.unref(a.fn);
        p.keys.clear();
        p.actions.clear();
    }
    // The fields of a panel's table that are there, put into it (add and set).
    static int panel_fields(lua_State* L, int t, App::ScriptUi::Panel& p, const char* what) {
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        if (lua_isnoneornil(L, t)) return 0;
        if (!lua_istable(L, t)) return fail("%s: the options are a table", what);
        t = lua_absindex(L, t);
        take_str(L, t, "title", &p.title);
        take_str(L, t, "icon", &p.icon);
        take_str(L, t, "subtitle", &p.subtitle);
        take_str(L, t, "empty", &p.empty);
        take_str(L, t, "badge", &p.badge);
        if (std::string in; take_str(L, t, "badge_ink", &in)) p.badge_ink = in.empty() ? kInkAccent : ink_named(in);
        if (field(L, t, "order") == LUA_TNUMBER) p.order = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        take_fn(L, t, "render", s, &p.render);
        take_fn(L, t, "open", s, &p.open);
        take_fn(L, t, "select", s, &p.select);
        take_fn(L, t, "menu", s, &p.menu);
        take_fn(L, t, "on_show", s, &p.on_show);
        take_fn(L, t, "on_hide", s, &p.on_hide);
        bool hints_given = false;
        if (field(L, t, "hints") == LUA_TTABLE) {
            hints_given = true;
            p.hints.clear();
            const int h = lua_gettop(L);
            const lua_Unsigned n = lua_rawlen(L, h);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                if (lua_rawgeti(L, h, static_cast<lua_Integer>(i)) == LUA_TTABLE) {
                    const std::vector<std::string> two = strings_at(L, -1);
                    if (two.size() >= 2) p.hints.emplace_back(two[0], two[1]);
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        // keys = { d = fn, ["<C-r>"] = fn } or { {"d", fn, "delete"}, ... } (the third, a hint)
        if (field(L, t, "keys") == LUA_TTABLE) {
            const int k = lua_gettop(L);
            for (App::ScriptUi::Panel::Key& old : p.keys) s.unref(old.fn);
            p.keys.clear();
            std::vector<std::pair<std::string, std::string>> said;
            auto add_key = [&](std::string keys, int fn_at, std::string desc) -> bool {
                std::vector<MapKey> v;
                std::string err;
                if (!parse_keys(keys, a.cfg_.key_leader, &v, &err) || v.size() != 1) {
                    fail("%s: \"%s\" is not one key%s%s", what, keys.c_str(), err.empty() ? "" : ": ", err.c_str());
                    return false;
                }
                lua_pushvalue(L, fn_at);
                App::ScriptUi::Panel::Key key{std::move(keys), v[0], luaL_ref(L, LUA_REGISTRYINDEX)};
                if (!desc.empty()) said.emplace_back(key.keys, std::move(desc));
                p.keys.push_back(std::move(key));
                return true;
            };
            const lua_Unsigned n = lua_rawlen(L, k);
            if (n > 0) {
                for (lua_Unsigned i = 1; i <= n; ++i) {
                    lua_rawgeti(L, k, static_cast<lua_Integer>(i));
                    const int e = lua_gettop(L);
                    bool ok = true;
                    if (lua_istable(L, e)) {
                        lua_rawgeti(L, e, 1);
                        lua_rawgeti(L, e, 2);
                        lua_rawgeti(L, e, 3);
                        if (is_str(L, e + 1) && lua_isfunction(L, e + 2))
                            ok = add_key(std::string(str_at(L, e + 1)), e + 2, is_str(L, e + 3) ? std::string(str_at(L, e + 3)) : std::string());
                        lua_settop(L, e);
                    }
                    lua_pop(L, 1);
                    if (!ok) return -1;
                }
            } else {
                lua_pushnil(L);
                while (lua_next(L, k)) {
                    if (lua_type(L, -2) == LUA_TSTRING && lua_isfunction(L, -1) && !add_key(std::string(str_at(L, -2)), lua_gettop(L), {})) return -1;
                    lua_pop(L, 1);
                }
            }
            if (!hints_given && !said.empty()) p.hints = std::move(said);
        }
        lua_pop(L, 1);
        // actions = { {icon = "refresh", tip = "Refresh", run = fn}, ... }: buttons in its header
        if (field(L, t, "actions") == LUA_TTABLE) {
            const int ac = lua_gettop(L);
            for (App::ScriptUi::Panel::Action& old : p.actions) s.unref(old.fn);
            p.actions.clear();
            const lua_Unsigned n = lua_rawlen(L, ac);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                if (lua_rawgeti(L, ac, static_cast<lua_Integer>(i)) == LUA_TTABLE) {
                    App::ScriptUi::Panel::Action act;
                    act.icon = field_str(L, -1, "icon");
                    act.tip = field_str(L, -1, "tip");
                    take_fn(L, -1, "run", s, &act.fn);
                    if (act.fn != LUA_NOREF) p.actions.push_back(std::move(act));
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        if (field(L, t, "rows") == LUA_TTABLE) {
            s.unref(p.rows_ref);
            lua_pushvalue(L, -1);
            p.rows_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            script_panel_rows(L, -1, p);
            if (!p.rows.empty() && p.sel >= p.rows.size()) p.sel = static_cast<u32>(p.rows.size() - 1);
        }
        lua_pop(L, 1);
        ++s.panels_gen;
        a.dirty_ = true;
        return 0;
    }
    // blit.panel.add(id, {title =, icon =, side = "left" or "right", render = fn, rows =, open =, ...}) -> id
    static int panel_add(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.panel.add: a panel's id is wanted");
        if (!lua_istable(L, 2)) return fail("blit.panel.add: the panel's options are a table");
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        const std::string side = field_str(L, 2, "side", "left");
        if (side != "left" && side != "right") return fail("blit.panel.add: side is \"left\" (a tab of the side panel) or \"right\" (a tool window)");
        App::ScriptUi::Panel fresh;
        App::ScriptUi::Panel* p = s.panel(id);
        if (p) {  // (made again: what it had goes, where it was chosen stays)
            if (p->right != (side == "right") && app(L).plugins().script_panel_shown(id)) app(L).plugins().script_panel_hide(id);
            panel_refs_gone(s, *p);
            fresh.sel = p->sel, fresh.top = p->top, fresh.shown = p->shown;
            *p = std::move(fresh);
        } else {
            s.panels.push_back(std::move(fresh));
            p = &s.panels.back();
        }
        p->id = id;
        p->title = id;
        p->right = side == "right";
        p->owner = owner(L);
        p->empty = "Nothing here";
        if (panel_fields(L, 2, *p, "blit.panel.add") < 0) return -1;
        p = s.panel(id);
        if (p && p->shown) p->rendered = false, app(L).plugins().script_panel_render(id, true);
        lua_pushlstring(L, id.data(), id.size());
        return 1;
    }
    // blit.panel.set(id, {fields}): what is given changed (rows, title, subtitle, badge, keys, ...)
    static int panel_set(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.set");
        if (!p) return -1;
        return panel_fields(L, 2, *p, "blit.panel.set");
    }
    // blit.panel.refresh(id): its render function called again (now, if it is on show)
    static int panel_refresh(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.refresh");
        if (!p) return -1;
        App& a = app(L);
        const std::string id = p->id;
        p->rendered = false;
        if (a.plugins().script_panel_shown(id)) a.plugins().script_panel_render(id, true);
        a.dirty_ = true;
        return 0;
    }
    static int panel_show(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.show");
        if (!p) return -1;
        const std::string id = p->id;
        lua_pushboolean(L, app(L).plugins().script_panel_show(id, field_bool(L, 2, "focus", false)));
        return 1;
    }
    static int panel_hide(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.hide");
        if (!p) return -1;
        const std::string id = p->id;
        lua_pushboolean(L, app(L).plugins().script_panel_hide(id));
        return 1;
    }
    // blit.panel.toggle(id) -> whether it is on show now
    static int panel_toggle(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.toggle");
        if (!p) return -1;
        App& a = app(L);
        const std::string id = p->id;
        if (a.plugins().script_panel_shown(id)) a.plugins().script_panel_hide(id);
        else a.plugins().script_panel_show(id, field_bool(L, 2, "focus", false));
        lua_pushboolean(L, a.plugins().script_panel_shown(id));
        return 1;
    }
    static int panel_visible(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.panel.visible: a panel's id is wanted");
        lua_pushboolean(L, app(L).plugins().script_panel_shown(std::string(str_at(L, 1))));
        return 1;
    }
    // blit.panel.select(id, n): row n chosen (from 1)
    static int panel_select(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.select");
        if (!p) return -1;
        i64 n = 0;
        if (!int_at(L, 2, &n)) return fail("blit.panel.select: a row's number is wanted");
        if (!p->rows.empty()) p->sel = static_cast<u32>(std::clamp<i64>(n - 1, 0, static_cast<i64>(p->rows.size()) - 1));
        if (p->sel < p->top) p->top = p->sel;
        if (p->body && p->sel >= p->top + p->body) p->top = p->sel + 1 - p->body;
        ++ui(L).panels_gen;
        app(L).dirty_ = true;
        return 0;
    }
    // blit.panel.selected(id) -> the row (as given), its number; nil if none
    static int panel_selected(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.selected");
        if (!p) return -1;
        if (p->sel >= p->rows.size()) return 0;
        if (p->rows_ref != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, p->rows_ref);
            lua_rawgeti(L, -1, static_cast<lua_Integer>(p->sel) + 1);
            lua_remove(L, -2);
        } else {
            lua_pushlstring(L, p->rows[p->sel].text.data(), p->rows[p->sel].text.size());
        }
        lua_pushinteger(L, static_cast<lua_Integer>(p->sel) + 1);
        return 2;
    }
    // blit.panel.badge(id, text, ink): on its button ("" or nil: none)
    static int panel_badge(lua_State* L) {
        App::ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.badge");
        if (!p) return -1;
        p->badge = is_str(L, 2) || lua_type(L, 2) == LUA_TNUMBER ? std::string(str_at(L, 2)) : std::string();
        p->badge_ink = is_str(L, 3) ? ink_named(str_at(L, 3)) : kInkAccent;
        if (p->badge_ink == 0) p->badge_ink = kInkAccent;
        ++ui(L).panels_gen;
        app(L).dirty_ = true;
        return 0;
    }
    static int panel_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.panel.remove: a panel's id is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        if (!s.panel(id)) {
            lua_pushboolean(L, 0);
            return 1;
        }
        if (a.plugins().script_panel_shown(id)) a.plugins().script_panel_hide(id);
        if (App::ScriptUi::Panel* p = s.panel(id)) {
            if (a.panel_script_id_ == id) a.panel_close_script(id, false);
            if (a.right_script_id_ == id) a.right_close(), a.right_script_id_.clear();
            panel_refs_gone(s, *p);
            std::erase_if(s.panels, [&](const App::ScriptUi::Panel& q) { return q.id == id; });
            ++s.panels_gen;
        }
        a.dirty_ = true;
        lua_pushboolean(L, 1);
        return 1;
    }
    // blit.panel.list() -> { {id =, title =, side =, shown =, plugin =}, ... }
    static int panel_list(lua_State* L) {
        App& a = app(L);
        const App::ScriptUi& s = ui(L);
        lua_createtable(L, static_cast<int>(s.panels.size()), 0);
        lua_Integer i = 0;
        for (const App::ScriptUi::Panel& p : s.panels) {
            lua_createtable(L, 0, 5);
            lua_pushlstring(L, p.id.data(), p.id.size());
            lua_setfield(L, -2, "id");
            lua_pushlstring(L, p.title.data(), p.title.size());
            lua_setfield(L, -2, "title");
            lua_pushstring(L, p.right ? "right" : "left");
            lua_setfield(L, -2, "side");
            lua_pushboolean(L, a.plugins().script_panel_shown(p.id));
            lua_setfield(L, -2, "shown");
            lua_pushlstring(L, p.owner.data(), p.owner.size());
            lua_setfield(L, -2, "plugin");
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }

    // blit.toolbar.add(id, {icon =, text =, tip =, ink =, run = fn, lit =, enabled =}): a button on the toolbar
    static int toolbar_fields(lua_State* L, int t, App::ScriptUi::ToolButton& b) {
        App::ScriptUi& s = ui(L);
        take_str(L, t, "icon", &b.icon);
        take_str(L, t, "text", &b.text);
        take_str(L, t, "tip", &b.tip);
        if (std::string in; take_str(L, t, "ink", &in)) b.ink = ink_named(in);
        take_fn(L, t, "run", s, &b.fn);
        b.lit = field_bool(L, t, "lit", b.lit);
        b.enabled = field_bool(L, t, "enabled", b.enabled);
        app(L).dirty_ = true;
        return 0;
    }
    static int toolbar_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.toolbar.add: an id and the button's options are wanted");
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        App::ScriptUi::ToolButton* b = nullptr;
        for (App::ScriptUi::ToolButton& have : s.toolbar)
            if (have.id == id) b = &have;
        if (!b) {
            s.toolbar.emplace_back();
            b = &s.toolbar.back();
            b->id = id;
        }
        b->owner = owner(L);
        if (field(L, 2, "run") != LUA_TFUNCTION) {
            lua_pop(L, 1);
            return fail("blit.toolbar.add: run, a function, is wanted");
        }
        lua_pop(L, 1);
        return toolbar_fields(L, 2, *b);
    }
    static int toolbar_set(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.toolbar.set: an id and fields are wanted");
        for (App::ScriptUi::ToolButton& b : ui(L).toolbar)
            if (b.id == str_at(L, 1)) return toolbar_fields(L, 2, b);
        return fail("blit.toolbar.set: no button \"%s\"", lua_tostring(L, 1));
    }
    static int toolbar_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.toolbar.remove: an id is wanted");
        App::ScriptUi& s = ui(L);
        const size_t had = s.toolbar.size();
        std::erase_if(s.toolbar, [&](App::ScriptUi::ToolButton& b) {
            if (b.id != str_at(L, 1)) return false;
            s.unref(b.fn);
            return true;
        });
        app(L).dirty_ = true;
        lua_pushboolean(L, s.toolbar.size() != had);
        return 1;
    }

    // blit.status.add(id, {text =, ink =, side = "right" or "left", priority =, run = fn}) or (id, text)
    static int status_fields(lua_State* L, int t, App::ScriptUi::StatusItem& it) {
        App::ScriptUi& s = ui(L);
        if (is_str(L, t) || lua_type(L, t) == LUA_TNUMBER) {
            it.text = std::string(str_at(L, t));
        } else if (lua_istable(L, t)) {
            take_str(L, t, "text", &it.text);
            take_str(L, t, "tip", &it.tip);
            if (std::string in; take_str(L, t, "ink", &in)) std::tie(it.ink, it.style) = ink_style_named(in);
            if (std::string side; take_str(L, t, "side", &side)) it.left = side == "left";
            it.priority = static_cast<int>(std::clamp<i64>(field_int(L, t, "priority", it.priority), 0, 9));
            take_fn(L, t, "run", s, &it.fn);
        } else if (!lua_isnoneornil(L, t)) {
            return fail("blit.status: the item is text or a table");
        }
        if (const size_t nl = it.text.find('\n'); nl != std::string::npos) it.text.resize(nl);
        ++s.status_gen;
        app(L).dirty_ = true;
        return 0;
    }
    static int status_add(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.status.add: an id is wanted");
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        App::ScriptUi::StatusItem* it = nullptr;
        for (App::ScriptUi::StatusItem& have : s.status_items)
            if (have.id == id) it = &have;
        if (!it) {
            s.status_items.emplace_back();
            it = &s.status_items.back();
            it->id = id;
        }
        it->owner = owner(L);
        return status_fields(L, 2, *it);
    }
    static int status_set(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.status.set: an id is wanted");
        for (App::ScriptUi::StatusItem& it : ui(L).status_items)
            if (it.id == str_at(L, 1)) return status_fields(L, 2, it);
        return fail("blit.status.set: no item \"%s\" (blit.status.add makes one)", lua_tostring(L, 1));
    }
    static int status_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.status.remove: an id is wanted");
        App::ScriptUi& s = ui(L);
        const size_t had = s.status_items.size();
        std::erase_if(s.status_items, [&](App::ScriptUi::StatusItem& it) {
            if (it.id != str_at(L, 1)) return false;
            s.unref(it.fn);
            return true;
        });
        ++s.status_gen;
        app(L).dirty_ = true;
        lua_pushboolean(L, s.status_items.size() != had);
        return 1;
    }

    // A key of the command menu as written: "<space>" or "SPC" for Space.
    static std::string menu_keys_of(std::string_view k) {
        std::string out;
        for (size_t i = 0; i < k.size();) {
            if (k.substr(i).starts_with("<space>") || k.substr(i).starts_with("<Space>")) out += ' ', i += 7;
            else if (k.substr(i).starts_with("SPC")) out += ' ', i += 3;
            else out += k[i++];
        }
        return out;
    }
    // blit.menu.add(keys, label, fn or "Command title"), or (keys, {label =, run = fn or command = or vim =})
    static int menu_add(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.menu.add: keys are wanted (after the menu's key: \"x\", \"gx\")");
        App::ScriptUi& s = ui(L);
        App::ScriptUi::MenuKey m;
        m.keys = menu_keys_of(str_at(L, 1));
        m.owner = owner(L);
        int what = 3;
        if (lua_istable(L, 2)) {
            m.label = field_str(L, 2, "label");
            m.command = field_str(L, 2, "command");
            m.vim = field_str(L, 2, "vim");
            take_fn(L, 2, "run", s, &m.fn);
            what = 0;
        } else if (is_str(L, 2)) {
            m.label = std::string(str_at(L, 2));
        }
        if (what == 3) {
            if (lua_isfunction(L, 3)) {
                lua_pushvalue(L, 3);
                m.fn = luaL_ref(L, LUA_REGISTRYINDEX);
            } else if (is_str(L, 3)) {
                m.command = std::string(str_at(L, 3));
            }
        }
        if (m.fn == LUA_NOREF && m.command.empty() && m.vim.empty()) return fail("blit.menu.add: what the key does is a function, a command's title, or {vim = keys}");
        if (m.label.empty()) m.label = !m.command.empty() ? m.command : m.vim;
        for (App::ScriptUi::MenuKey& have : s.menu_keys)
            if (have.keys == m.keys) {
                s.unref(have.fn);
                have = std::move(m);
                ++s.menu_gen;
                return 0;
            }
        s.menu_keys.push_back(std::move(m));
        ++s.menu_gen;
        return 0;
    }
    // blit.menu.group(keys, label): a key that leads to more
    static int menu_group(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty() || !is_str(L, 2)) return fail("blit.menu.group: keys and a label are wanted");
        App::ScriptUi& s = ui(L);
        App::ScriptUi::MenuKey m;
        m.keys = menu_keys_of(str_at(L, 1));
        m.label = std::string(str_at(L, 2));
        m.group = true;
        m.owner = owner(L);
        std::erase_if(s.menu_keys, [&](App::ScriptUi::MenuKey& have) {
            if (have.keys != m.keys) return false;
            s.unref(have.fn);
            return true;
        });
        s.menu_keys.push_back(std::move(m));
        ++s.menu_gen;
        return 0;
    }
    static int menu_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.menu.remove: keys are wanted");
        App::ScriptUi& s = ui(L);
        const std::string keys = menu_keys_of(str_at(L, 1));
        const size_t had = s.menu_keys.size();
        std::erase_if(s.menu_keys, [&](App::ScriptUi::MenuKey& m) {
            if (m.keys != keys) return false;
            s.unref(m.fn);
            return true;
        });
        ++s.menu_gen;
        lua_pushboolean(L, s.menu_keys.size() != had);
        return 1;
    }
    // blit.menu.context(where, id, {label =, run = fn(ctx) or command =, when = fn(ctx), keys =}):
    // an item of the right-click menu of the editor ("editor") or of the file
    // tree ("tree"); the same id again puts it in that one's place.
    static int menu_context(lua_State* L) {
        static constexpr std::string_view kWheres[] = {"editor", "tree"};
        if (!is_str(L, 1) || std::ranges::find(kWheres, str_at(L, 1)) == std::end(kWheres)) return fail("blit.menu.context: which menu: \"editor\" or \"tree\"");
        if (!is_str(L, 2) || str_at(L, 2).empty()) return fail("blit.menu.context: an id is wanted");
        if (!lua_istable(L, 3)) return fail("blit.menu.context: {label =, run =} is wanted");
        App::ScriptUi& s = ui(L);
        App::ScriptUi::ContextItem c;
        c.where = std::string(str_at(L, 1));
        c.id = std::string(str_at(L, 2));
        c.owner = owner(L);
        c.label = field_str(L, 3, "label");
        c.command = field_str(L, 3, "command");
        c.keys = field_str(L, 3, "keys");
        if (c.label.empty()) c.label = c.command;
        if (c.label.empty()) return fail("blit.menu.context: a label is wanted");
        take_fn(L, 3, "run", s, &c.fn);
        if (c.fn == LUA_NOREF && c.command.empty()) return fail("blit.menu.context: what it does is run = a function, or command = a command's title");
        take_fn(L, 3, "when", s, &c.when);
        for (App::ScriptUi::ContextItem& have : s.context_items)
            if (have.where == c.where && have.id == c.id) {
                s.unref(have.fn), s.unref(have.when);
                have = std::move(c);
                return 0;
            }
        s.context_items.push_back(std::move(c));
        return 0;
    }
    // blit.menu.context_remove(where, id) -> whether there was one
    static int menu_context_remove(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.menu.context_remove: which menu and an id are wanted");
        App::ScriptUi& s = ui(L);
        const size_t had = s.context_items.size();
        std::erase_if(s.context_items, [&](App::ScriptUi::ContextItem& c) {
            if (c.where != str_at(L, 1) || c.id != str_at(L, 2)) return false;
            s.unref(c.fn), s.unref(c.when);
            return true;
        });
        lua_pushboolean(L, s.context_items.size() != had);
        return 1;
    }

    // ------------------------------------------------ completion and hover sources

    // blit.complete.add(id, fn or {provide = fn, filetypes = {...}}); blit.hover.add(id, ...)
    static int source_add(lua_State* L, bool hover) {
        const char* what = hover ? "blit.hover.add" : "blit.complete.add";
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("%s: an id is wanted", what);
        App::ScriptUi& s = ui(L);
        App::ScriptUi::Source x;
        x.id = std::string(str_at(L, 1));
        x.owner = owner(L);
        x.hover = hover;
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            x.fn = luaL_ref(L, LUA_REGISTRYINDEX);
        } else if (lua_istable(L, 2)) {
            take_fn(L, 2, "provide", s, &x.fn);
            if (field(L, 2, "filetypes") == LUA_TTABLE) x.filetypes = strings_at(L, -1);
            else if (is_str(L, -1)) x.filetypes.emplace_back(str_at(L, -1));
            lua_pop(L, 1);
        }
        if (x.fn == LUA_NOREF) return fail("%s: what gives them is a function, or {provide = fn}", what);
        for (App::ScriptUi::Source& have : s.sources)
            if (have.hover == hover && have.id == x.id) {
                s.unref(have.fn);
                have = std::move(x);
                return 0;
            }
        s.sources.push_back(std::move(x));
        return 0;
    }
    static int source_remove(lua_State* L, bool hover) {
        if (!is_str(L, 1)) return fail("%s: an id is wanted", hover ? "blit.hover.remove" : "blit.complete.remove");
        App::ScriptUi& s = ui(L);
        const size_t had = s.sources.size();
        std::erase_if(s.sources, [&](App::ScriptUi::Source& x) {
            if (x.hover != hover || x.id != str_at(L, 1)) return false;
            s.unref(x.fn);
            return true;
        });
        lua_pushboolean(L, s.sources.size() != had);
        return 1;
    }
    static int complete_add(lua_State* L) { return source_add(L, false); }
    static int complete_remove(lua_State* L) { return source_remove(L, false); }
    static int hover_add(lua_State* L) { return source_add(L, true); }
    static int hover_remove(lua_State* L) { return source_remove(L, true); }

    // A completion item's kind by the protocol's names for them.
    static u8 item_kind(std::string_view name) {
        static constexpr std::string_view kKinds[] = {"text", "method", "function", "constructor", "field", "variable", "class", "interface", "module", "property", "unit", "value", "enum",
                                                      "keyword", "snippet", "color", "file", "reference", "folder", "enummember", "constant", "struct", "event", "operator", "typeparameter"};
        for (size_t i = 0; i < std::size(kKinds); ++i)
            if (kKinds[i] == name) return static_cast<u8>(i + 1);
        return 1;
    }
    // done(items): {"word", {label =, detail =, doc =, insert =, kind =, snippet =}, ...}
    static int complete_done_impl(lua_State* L) {
        if (!lua_istable(L, 1)) return 0;
        std::vector<CompletionItem> items;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
        for (lua_Integer i = 1; i <= n && items.size() < 5000; ++i) {
            lua_rawgeti(L, 1, i);
            CompletionItem it;
            if (is_str(L, -1)) {
                it.label = std::string(str_at(L, -1));
            } else if (lua_istable(L, -1)) {
                const int t = lua_gettop(L);
                it.label = field_str(L, t, "label");
                it.detail = field_str(L, t, "detail");
                it.doc = field_str(L, t, "doc");
                it.insert = field_str(L, t, "insert");
                it.filter = field_str(L, t, "filter");
                it.kind = item_kind(field_str(L, t, "kind", "text"));
                if (field(L, t, "snippet") != LUA_TNIL) it.snippet = lua_toboolean(L, -1);
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
            if (it.label.empty()) continue;
            if (it.insert.empty()) it.insert = it.label;
            if (it.filter.empty()) it.filter = it.label;
            items.push_back(std::move(it));
        }
        const u64 doc = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(1))), at = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(2)));
        app(L).lsp().comp_script(doc, at, lua_tostring(L, lua_upvalueindex(3)), std::move(items));
        return 0;
    }
    // done(lines): a string (its lines), or {"line", {text =, ink =}, ...}
    static int hover_done_impl(lua_State* L) {
        std::vector<LspFeature::HoverLine> lines;
        auto add = [&](std::string_view text, std::string_view ink) {
            for (const std::string& l : split_lines(text)) {
                LspFeature::HoverLine h;
                h.rule = l == "---";
                if (!h.rule) h.text = l;
                std::tie(h.ink, h.style) = ink_style_named(ink);
                lines.push_back(std::move(h));
            }
        };
        if (is_str(L, 1)) {
            add(str_at(L, 1), "");
        } else if (lua_istable(L, 1)) {
            const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
            for (lua_Integer i = 1; i <= n && lines.size() < 500; ++i) {
                lua_rawgeti(L, 1, i);
                if (is_str(L, -1)) add(str_at(L, -1), "");
                else if (lua_istable(L, -1)) add(field_str(L, lua_gettop(L), "text"), field_str(L, lua_gettop(L), "ink"));
                lua_pop(L, 1);
            }
        }
        while (!lines.empty() && lines.back().text.empty() && !lines.back().rule) lines.pop_back();
        const u64 doc = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(1))), at = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(2)));
        app(L).lsp().hover_script(doc, at, std::move(lines));
        return 0;
    }

    // ------------------------------------------------ documents

    // blit.doc._new({name =, lines = or text =, readonly =, where =, filetype =, focus =}) -> buffer
    static int doc_new(lua_State* L) {
        if (!lua_isnoneornil(L, 1) && !lua_istable(L, 1)) return fail("blit.doc.new: {name =, lines =, where =} is wanted");
        App& a = app(L);
        if (!a.font_) return fail("blit.doc.new: not before the window is there (from VimEnter, a command or a key)");
        const std::string where = field_str(L, 1, "where", "tab");
        if (where != "tab" && where != "right" && where != "below" && where != "bottom") return fail("blit.doc.new: where is \"tab\", \"right\", \"below\" or \"bottom\"");
        std::string text = field_str(L, 1, "text");
        if (field(L, 1, "lines") == LUA_TTABLE) {
            for (const std::string& line : strings_at(L, -1)) text += line + "\n";
            if (!text.empty()) text.pop_back();
        }
        lua_pop(L, 1);
        bool read_only = true, focus = true;
        if (field(L, 1, "readonly") != LUA_TNIL) read_only = lua_toboolean(L, -1);
        lua_pop(L, 1);
        if (field(L, 1, "focus") != LUA_TNIL) focus = lua_toboolean(L, -1);
        lua_pop(L, 1);
        const u64 id = a.plugins().script_doc_open(field_str(L, 1, "name", "untitled"), text, read_only, where, field_str(L, 1, "filetype"), focus);
        if (!id) return fail("blit.doc.new: there was no room for it");
        ui(L).docs.emplace_back(id, owner(L));
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }
    // blit.doc.show(buffer, {focus =}) -> whether it is open
    static int doc_show(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.doc.show: no such buffer");
        bool focus = true;
        if (lua_istable(L, 2) && field(L, 2, "focus") != LUA_TNIL) focus = lua_toboolean(L, -1);
        lua_pushboolean(L, app(L).plugins().script_doc_show(d->id, focus));
        return 1;
    }
    // blit.doc.is_open(buffer)
    static int doc_is_open(lua_State* L) {
        i64 id = 0;
        lua_pushboolean(L, int_at(L, 1, &id) && id > 0 && app(L).find_doc(static_cast<u64>(id)) != nullptr);
        return 1;
    }

    // ------------------------------------------------ the layout

    static constexpr const char* kPanelTabs[] = {"files", "problems", "git", "profile", "debug", "build", "tests", "targets"};
    static constexpr const char* kRightTools[] = {"", "outline", "history", "messages"};
    // blit.layout.get() -> {panel = {open =, tab =, width =}, right = tool or false, dock = shown, splits = n}
    static int layout_get(lua_State* L) {
        App& a = app(L);
        lua_createtable(L, 0, 4);
        lua_createtable(L, 0, 3);
        lua_pushboolean(L, a.panel_is_open());
        lua_setfield(L, -2, "open");
        const u32 tab = a.panel_tab();
        if (!a.panel_script_id_.empty()) lua_pushlstring(L, a.panel_script_id_.data(), a.panel_script_id_.size());
        else lua_pushstring(L, tab < std::size(kPanelTabs) ? kPanelTabs[tab] : "files");
        lua_setfield(L, -2, "tab");
        lua_pushinteger(L, a.cfg_.panel_width);
        lua_setfield(L, -2, "width");
        lua_setfield(L, -2, "panel");
        const int tool = a.right_tool();
        if (tool == App::kRightScript) lua_pushlstring(L, a.right_script_id_.data(), a.right_script_id_.size());
        else if (tool > 0 && tool < static_cast<int>(std::size(kRightTools))) lua_pushstring(L, kRightTools[tool]);
        else lua_pushboolean(L, false);
        lua_setfield(L, -2, "right");
        lua_pushboolean(L, a.dock_pane() != nullptr);
        lua_setfield(L, -2, "dock");
        lua_pushinteger(L, static_cast<lua_Integer>(a.panes_.size() - (a.dock_pane() ? 1 : 0)));
        lua_setfield(L, -2, "splits");
        return 1;
    }
    // ------------------------------------------------ git, language servers, problems (read, and fed)

    // JSON, from a Lua value (a table with 1..n is an array, one with other
    // keys an object; nil null). False for what JSON cannot hold.
    static bool json_of(lua_State* L, int i, std::string& out, int depth = 0) {
        i = lua_absindex(L, i);
        switch (lua_type(L, i)) {
            case LUA_TNIL: out += "null"; return true;
            case LUA_TBOOLEAN: out += lua_toboolean(L, i) ? "true" : "false"; return true;
            case LUA_TNUMBER: {
                char b[40];
                if (lua_isinteger(L, i)) std::snprintf(b, sizeof b, "%lld", static_cast<long long>(lua_tointeger(L, i)));
                else std::snprintf(b, sizeof b, "%.17g", static_cast<double>(lua_tonumber(L, i)));
                out += b;
                return true;
            }
            case LUA_TSTRING: json::quote(out, str_at(L, i)); return true;
            case LUA_TTABLE: break;
            default: return false;
        }
        if (depth > 32 || !lua_checkstack(L, 4)) return false;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, i));
        if (n > 0) {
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
    // And a JSON value as Lua's (null: nil), on the stack.
    static void push_json(lua_State* L, json::Value v, int depth = 0) {
        if (depth > 64 || !lua_checkstack(L, 4)) return lua_pushnil(L);
        switch (v.type()) {
            case json::Type::Bool: lua_pushboolean(L, v.boolean()); return;
            case json::Type::Number: {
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
                    push_json(L, e, depth + 1);
                    lua_rawseti(L, -2, ++k);
                }
                return;
            }
            case json::Type::Object: {
                lua_createtable(L, 0, static_cast<int>(std::min<size_t>(v.size(), 1u << 16)));
                for (json::Value m : v) {
                    lua_pushlstring(L, m.key().data(), m.key().size());
                    push_json(L, m, depth + 1);
                    lua_rawset(L, -3);
                }
                return;
            }
            default: lua_pushnil(L); return;
        }
    }

    // blit.git.status() -> {root =, branch =, head =, upstream =, ahead =, behind =, origin =,
    //   merging =, rebasing =, files = {{path =, index =, work =, staged =, conflict =}, ...}}
    // or nil (not in a repository, or git off). What the Git tab knows: the GitStatus event
    // says when it changes.
    static int git_status(lua_State* L) {
        const GitStatus* st = app(L).git().status_known();
        if (!st || !st->repo) return lua_pushnil(L), 1;
        lua_createtable(L, 0, 12);
        auto text = [&](const char* k, const std::string& v) {
            lua_pushlstring(L, v.data(), v.size());
            lua_setfield(L, -2, k);
        };
        text("root", st->root);
        text("branch", st->branch);
        text("head", st->head);
        text("upstream", st->upstream);
        text("origin", st->origin);
        lua_pushinteger(L, st->ahead);
        lua_setfield(L, -2, "ahead");
        lua_pushinteger(L, st->behind);
        lua_setfield(L, -2, "behind");
        lua_pushboolean(L, st->merging);
        lua_setfield(L, -2, "merging");
        lua_pushboolean(L, st->rebasing);
        lua_setfield(L, -2, "rebasing");
        lua_createtable(L, static_cast<int>(std::min<size_t>(st->entries.size(), 1u << 16)), 0);
        lua_Integer k = 0;
        for (const GitEntry& e : st->entries) {
            lua_createtable(L, 0, 5);
            text("path", e.path);
            const char ix[2] = {e.index, 0}, wk[2] = {e.work, 0};
            lua_pushstring(L, ix);
            lua_setfield(L, -2, "index");
            lua_pushstring(L, wk);
            lua_setfield(L, -2, "work");
            lua_pushboolean(L, e.staged());
            lua_setfield(L, -2, "staged");
            lua_pushboolean(L, e.conflict);
            lua_setfield(L, -2, "conflict");
            lua_rawseti(L, -2, ++k);
        }
        lua_setfield(L, -2, "files");
        return 1;
    }
    // blit.git.branches() -> {{name =, current =, remote =}, ...} (nil: no repository)
    static int git_branches(lua_State* L) {
        const std::vector<GitBranch>* bs = app(L).git().branches_known();
        if (!bs) return lua_pushnil(L), 1;
        lua_createtable(L, static_cast<int>(std::min<size_t>(bs->size(), 1u << 16)), 0);
        lua_Integer k = 0;
        for (const GitBranch& b : *bs) {
            lua_createtable(L, 0, 3);
            lua_pushlstring(L, b.name.data(), b.name.size());
            lua_setfield(L, -2, "name");
            lua_pushboolean(L, b.current);
            lua_setfield(L, -2, "current");
            lua_pushboolean(L, b.remote);
            lua_setfield(L, -2, "remote");
            lua_rawseti(L, -2, ++k);
        }
        return 1;
    }
    // blit.git.on(fn): fn({branch =, root =}) whenever git's status is read again (the GitStatus event's handler); its id, for blit.off.
    static int git_on(lua_State* L) {
        if (!lua_isfunction(L, 1)) return fail("blit.git.on: a function is wanted");
        lua_settop(L, 1);
        lua_pushstring(L, "GitStatus");
        lua_insert(L, 1);
        return on_events(L);
    }

    // blit.lsp.request(buf, method, params, fn): a request to the buffer's language server (0 or nil: the one in
    // front); params a table (textDocument = {uri =} put in for a textDocument/ method that has none); fn(result, err)
    // with the answer as Lua's (err: why it failed). False: no server is running for it.
    static int lsp_request(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.lsp.request: no such buffer");
        if (!is_str(L, 2)) return fail("blit.lsp.request: buffer, method, params, function");
        if (!lua_isnoneornil(L, 3) && !lua_istable(L, 3)) return fail("blit.lsp.request: the params are a table");
        if (!lua_isfunction(L, 4)) return fail("blit.lsp.request: the last argument is the function the answer goes to");
        App& a = app(L);
        const std::string method(str_at(L, 2));
        std::string params;
        if (lua_istable(L, 3) && !json_of(L, 3, params)) return fail("blit.lsp.request: the params hold what JSON cannot (a function, or keys that are not strings)");
        if (method.starts_with("textDocument/") && (params.empty() || params.find("\"textDocument\"") == std::string::npos)) {
            const std::string uri = a.lsp_->uri_of(d->id);
            if (uri.empty()) return lua_pushboolean(L, false), 1;
            std::string td = R"({"textDocument":{"uri":)";
            json::quote(td, uri);
            td += "}";
            params = params.size() > 2 ? td + "," + params.substr(1) : td + "}";
        }
        App::ScriptUi& s = ui(L);
        const u64 tag = s.next_lsp_ask++;
        if (!a.lsp_->request_raw(d->id, method, params, tag)) return lua_pushboolean(L, false), 1;
        lua_pushvalue(L, 4);
        s.lsp_asks[tag] = {luaL_ref(L, LUA_REGISTRYINDEX), owner(L)};
        lua_pushboolean(L, true);
        return 1;
    }
    // blit.lsp.uri(buf) -> the buffer's URI as its language server knows it (nil: none)
    static int lsp_uri(lua_State* L) {
        Doc* d = doc_at(L, 1);
        const std::string uri = d ? app(L).lsp_->uri_of(d->id) : std::string();
        if (uri.empty()) lua_pushnil(L);
        else lua_pushlstring(L, uri.data(), uri.size());
        return 1;
    }

    // blit.diagnostics.get(buf) -> the language servers' problems in the buffer:
    // {{line =, col =, end_line =, end_col =, severity = 1..4, message =, source =, code =}, ...}
    static int diagnostics_get(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.diagnostics.get: no such buffer");
        const std::vector<Diagnostic>* list = app(L).lsp_->diagnostics_of(d->id);
        lua_createtable(L, list ? static_cast<int>(std::min<size_t>(list->size(), 1u << 16)) : 0, 0);
        if (!list) return 1;
        const Buffer& b = d->ed.buf;
        lua_Integer k = 0;
        for (const Diagnostic& x : *list) {
            const u64 s0 = std::min<u64>(x.start, b.size()), s1 = std::min<u64>(x.end, b.size());
            const u64 l0 = b.line_of(s0), l1 = b.line_of(s1);
            lua_createtable(L, 0, 8);
            lua_pushinteger(L, static_cast<lua_Integer>(l0 + 1));
            lua_setfield(L, -2, "line");
            lua_pushinteger(L, static_cast<lua_Integer>(s0 - b.line_start(l0) + 1));
            lua_setfield(L, -2, "col");
            lua_pushinteger(L, static_cast<lua_Integer>(l1 + 1));
            lua_setfield(L, -2, "end_line");
            lua_pushinteger(L, static_cast<lua_Integer>(s1 - b.line_start(l1) + 1));
            lua_setfield(L, -2, "end_col");
            lua_pushinteger(L, x.severity);
            lua_setfield(L, -2, "severity");
            lua_pushlstring(L, x.message.data(), x.message.size());
            lua_setfield(L, -2, "message");
            lua_pushlstring(L, x.source.data(), x.source.size());
            lua_setfield(L, -2, "source");
            lua_pushlstring(L, x.code.data(), x.code.size());
            lua_setfield(L, -2, "code");
            lua_rawseti(L, -2, ++k);
        }
        return 1;
    }
    // blit.diagnostics.set(ns, items[, title]): a linter's problems in the Problems tab, as a build's are (F8 goes to
    // them), each {path = (from the project folder, or whole) or buf =, line =, col =, severity = 1 error, 2 warning,
    // message =, code =}; they replace what the namespace (blit.ns) set before. An empty list takes them away.
    static int diagnostics_set(lua_State* L) {
        i64 ns = 0;
        if (!int_at(L, 1, &ns) || ns <= 0) return fail("blit.diagnostics.set: a namespace (blit.ns) is wanted");
        if (!lua_istable(L, 2)) return fail("blit.diagnostics.set: a list of {path =, line =, col =, severity =, message =} is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        const std::string name = static_cast<size_t>(ns) <= s.namespaces.size() ? s.namespaces[static_cast<size_t>(ns) - 1] : std::to_string(ns);
        const std::string title = is_str(L, 3) ? std::string(str_at(L, 3)) : name;
        std::vector<BuildProblem> found;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 2));
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            if (lua_istable(L, -1)) {
                BuildProblem p;
                lua_getfield(L, -1, "path");
                if (lua_type(L, -1) == LUA_TSTRING) {
                    p.path = lua_tostring(L, -1);
                    if (!p.path.empty() && p.path[0] != '/' && !is_remote(p.path)) {
                        const std::string* root = a.panel_root();
                        p.path = (root ? *root : a.default_workdir()) + "/" + p.path;
                    }
                }
                lua_pop(L, 1);
                if (p.path.empty()) {
                    lua_getfield(L, -1, "buf");
                    if (lua_isinteger(L, -1))
                        if (Doc* d = a.find_doc(static_cast<u64>(lua_tointeger(L, -1))); d && !d->ed.path.empty()) p.path = full_path(d->ed.path);
                    lua_pop(L, 1);
                }
                lua_getfield(L, -1, "line");
                p.line = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 1));
                lua_pop(L, 1);
                lua_getfield(L, -1, "col");
                p.col = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 0));
                lua_pop(L, 1);
                lua_getfield(L, -1, "severity");
                p.severity = static_cast<u8>(std::clamp<lua_Integer>(lua_isinteger(L, -1) ? lua_tointeger(L, -1) : 1, 1, 2));
                lua_pop(L, 1);
                lua_getfield(L, -1, "message");
                if (lua_type(L, -1) == LUA_TSTRING) p.message = lua_tostring(L, -1);
                lua_pop(L, 1);
                lua_getfield(L, -1, "code");
                if (lua_type(L, -1) == LUA_TSTRING) p.code = lua_tostring(L, -1);
                lua_pop(L, 1);
                if (!p.path.empty() && !p.message.empty()) found.push_back(std::move(p));
            }
            lua_pop(L, 1);
        }
        const u64 id = App::ScriptUi::kDiagIds | static_cast<u64>(ns);
        a.build_forget(id);
        if (found.empty()) {
            s.diag_sets.erase(ns);
        } else {
            s.diag_sets[ns] = owner(L);
            a.builds().build_crashes(id, title, std::move(found));
        }
        return 0;
    }
    // blit.diagnostics.clear(ns): what it set taken away
    static int diagnostics_clear(lua_State* L) {
        i64 ns = 0;
        if (!int_at(L, 1, &ns)) return fail("blit.diagnostics.clear: a namespace (blit.ns) is wanted");
        app(L).build_forget(App::ScriptUi::kDiagIds | static_cast<u64>(ns));
        ui(L).diag_sets.erase(ns);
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

    // blit.quickfix.get() -> {title =, index = the entry gone to last (from 1; 0: none), items = {{path =, line =, col =, text =}, ...}}
    static int quickfix_get(lua_State* L) {
        const App& a = app(L);
        lua_createtable(L, 0, 3);
        lua_pushlstring(L, a.qf_.title.data(), a.qf_.title.size());
        lua_setfield(L, -2, "title");
        lua_pushinteger(L, static_cast<lua_Integer>(a.qf_.at + 1));
        lua_setfield(L, -2, "index");
        lua_createtable(L, static_cast<int>(a.qf_.items.size()), 0);
        lua_Integer i = 0;
        for (const ResultHit& h : a.qf_.items) {
            lua_createtable(L, 0, 4);
            lua_pushlstring(L, h.path.data(), h.path.size());
            lua_setfield(L, -2, "path");
            lua_pushinteger(L, static_cast<lua_Integer>(h.line) + 1);
            lua_setfield(L, -2, "line");
            lua_pushinteger(L, static_cast<lua_Integer>(h.col) + 1);
            lua_setfield(L, -2, "col");
            const std::string& text = h.label.empty() ? h.text : h.label;
            lua_pushlstring(L, text.data(), text.size());
            lua_setfield(L, -2, "text");
            lua_rawseti(L, -2, ++i);
        }
        lua_setfield(L, -2, "items");
        return 1;
    }
    // blit.quickfix.set({{path =, line =, col =, text =}, ...}, title): the list, for ]q [q and :cnext (its line and col from 1)
    static int quickfix_set(lua_State* L) {
        if (!lua_istable(L, 1)) return fail("blit.quickfix.set: a list of {path =, line =, col =, text =} is wanted");
        std::vector<ResultHit> items;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            if (lua_istable(L, -1)) {
                ResultHit h;
                lua_getfield(L, -1, "path");
                if (lua_type(L, -1) == LUA_TSTRING) {  // (a path from the project folder, or a full one)
                    std::string path = lua_tostring(L, -1);
                    if (!path.empty() && path[0] != '/' && !is_remote(path)) {
                        const std::string* root = app(L).panel_root();
                        path = (root ? *root : app(L).default_workdir()) + "/" + path;
                    }
                    h.path = path;
                }
                lua_pop(L, 1);
                lua_getfield(L, -1, "line");
                h.line = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 1) - 1);
                lua_pop(L, 1);
                lua_getfield(L, -1, "col");
                h.col = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 1) - 1);
                lua_pop(L, 1);
                lua_getfield(L, -1, "text");
                if (lua_type(L, -1) == LUA_TSTRING) h.label = lua_tostring(L, -1);
                lua_pop(L, 1);
                if (!h.path.empty()) items.push_back(std::move(h));
            }
            lua_pop(L, 1);
        }
        app(L).qf_set(is_str(L, 2) ? std::string(str_at(L, 2)) : std::string("Script"), std::move(items));
        return 0;
    }
    // blit.quickfix.go(n): to entry n (from 1), as :cc n
    static int quickfix_go(lua_State* L) {
        lua_pushboolean(L, app(L).qf_go(static_cast<i64>(luaL_checkinteger(L, 1)) - 1));
        return 1;
    }
    // blit.layout.set({panel = true, false or a tab ("files", "git", a plugin's panel), width = columns,
    //                  right = "outline", "history", "messages", a plugin's panel or false, dock = true or false})
    static int layout_set(lua_State* L) {
        if (!lua_istable(L, 1)) return fail("blit.layout.set: {panel =, right =, dock =} is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        Pane* const keys = a.pane_;
        if (field(L, 1, "width") != LUA_TNIL) {
            i64 cols = 0;
            if (!int_at(L, -1, &cols) || cols < 12 || cols > 200) return fail("blit.layout.set: width is a number of columns, 12 to 200");
            a.cfg_.panel_width = static_cast<int>(cols);
            a.dirty_ = true;
        }
        lua_pop(L, 1);
        const int panel = field(L, 1, "panel");
        if (panel == LUA_TBOOLEAN) {
            if (lua_toboolean(L, -1) != a.panel_is_open()) a.panel_toggle();
        } else if (panel == LUA_TSTRING) {
            const std::string_view tab = str_at(L, -1);
            size_t i = 0;
            while (i < std::size(kPanelTabs) && tab != kPanelTabs[i]) ++i;
            if (i < std::size(kPanelTabs)) a.panel_show_tab(static_cast<u32>(i));
            else if (const App::ScriptUi::Panel* p = s.panel(std::string(tab)); p && !p->right) a.panel_open_script(p->id, false);
            else return fail("blit.layout.set: no tab \"%s\" in the side panel", std::string(tab).c_str());
        } else if (panel != LUA_TNIL) {
            return fail("blit.layout.set: panel is true, false or a tab's name");
        }
        lua_pop(L, 1);
        const int right = field(L, 1, "right");
        if (right == LUA_TBOOLEAN && !lua_toboolean(L, -1)) {
            a.right_close();
        } else if (right == LUA_TSTRING) {
            const std::string_view tool = str_at(L, -1);
            int t = 1;
            while (t < static_cast<int>(std::size(kRightTools)) && tool != kRightTools[t]) ++t;
            if (t < static_cast<int>(std::size(kRightTools))) {
                if (a.right_tool() != t) a.right_toggle(t);
            } else if (const App::ScriptUi::Panel* p = s.panel(std::string(tool)); p && p->right) {
                a.right_show_script(p->id);
            } else {
                return fail("blit.layout.set: no tool \"%s\" on the right", std::string(tool).c_str());
            }
        } else if (right != LUA_TNIL) {
            return fail("blit.layout.set: right is false or a tool's name");
        }
        lua_pop(L, 1);
        if (field(L, 1, "dock") == LUA_TBOOLEAN) {
            const bool on = lua_toboolean(L, -1);
            if (!on) a.dock_hide();
            else if (!a.dock_pane()) {
                if (a.dock_hidden()) a.dock_show(keys);
                else a.term_toggle();  // (nothing in it yet: a terminal)
                if (std::ranges::any_of(a.panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == keys; })) a.focus_pane(keys);
            }
        }
        lua_pop(L, 1);
        a.dirty_ = true;
        return 0;
    }
    static int layout_equalize(lua_State* L) {
        app(L).splits_equal();
        return 0;
    }
    // Layouts by name, the folder's: kept (the splits, their files, the side
    // panel and the dock), put back, the names, forgotten.
    static int layout_save(lua_State* L) {
        lua_pushboolean(L, app(L).layout_save(std::string(str_at(L, 1))));
        return 1;
    }
    static int layout_restore(lua_State* L) {
        lua_pushboolean(L, app(L).layout_restore(std::string(str_at(L, 1))));
        return 1;
    }
    static int layout_names(lua_State* L) {
        const std::vector<std::string> names = app(L).layout_names();
        lua_createtable(L, static_cast<int>(names.size()), 0);
        for (size_t i = 0; i < names.size(); ++i) {
            lua_pushlstring(L, names[i].data(), names[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    static int layout_delete(lua_State* L) {
        lua_pushboolean(L, app(L).layout_delete(std::string(str_at(L, 1))));
        return 1;
    }

    // ------------------------------------------------ the file tree

    // A path as the tree is to find it: whole (its real path, when there is
    // one), or as given if it is from the tree's folder (whichever that is).
    static std::string tree_path(lua_State* L, int i) {
        std::string path(str_at(L, i));
        if (path.starts_with("~/") && SDL_getenv("HOME")) path = std::string(SDL_getenv("HOME")) + path.substr(1);
        while (path.starts_with("./")) path.erase(0, 2);
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        if (char buf[PATH_MAX]; !path.empty() && path[0] == '/' && ::realpath(path.c_str(), buf)) path = buf;
        return path;
    }
    // blit.tree.decorate(path, {text =, ink =, name_ink =}), or (path, nil) to take it away
    static int tree_decorate(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.tree.decorate: a path is wanted");
        App::ScriptUi& s = ui(L);
        const std::string path = tree_path(L, 1);
        if (lua_isnoneornil(L, 2)) {
            if (s.tree_decos.erase(path)) ++s.tree_gen, app(L).dirty_ = true;
            return 0;
        }
        if (!lua_istable(L, 2)) return fail("blit.tree.decorate: {text =, ink =, name_ink =} is wanted");
        App::ScriptTreeDeco d;
        d.owner = owner(L);
        d.text = field_str(L, 2, "text");
        const std::string ink = field_str(L, 2, "ink", "muted"), name_ink = field_str(L, 2, "name_ink");
        d.ink = ink_style_named(ink).first;
        if (!d.ink && ink != "text") return fail("blit.tree.decorate: unknown ink \"%s\"", ink.c_str());
        if (!name_ink.empty()) {
            d.name = true;
            d.name_ink = ink_style_named(name_ink).first;
            if (!d.name_ink && name_ink != "text") return fail("blit.tree.decorate: unknown ink \"%s\"", name_ink.c_str());
        }
        s.tree_decos[path] = std::move(d);
        ++s.tree_gen;
        app(L).dirty_ = true;
        return 0;
    }
    // blit.tree.clear(): the caller's decorations, all of them
    static int tree_clear(lua_State* L) {
        App::ScriptUi& s = ui(L);
        const std::string me = owner(L);
        if (std::erase_if(s.tree_decos, [&](const auto& kv) { return kv.second.owner == me; })) ++s.tree_gen, app(L).dirty_ = true;
        return 0;
    }
    static int tree_root(lua_State* L) {
        const std::string* root = app(L).panel_root();
        if (root) lua_pushlstring(L, root->data(), root->size());
        else lua_pushnil(L);
        return 1;
    }
    static int tree_selected(lua_State* L) {
        const std::string sel = app(L).panel_selected();
        if (sel.empty()) lua_pushnil(L);
        else lua_pushlstring(L, sel.data(), sel.size());
        return 1;
    }
    static int tree_refresh(lua_State* L) {
        app(L).panel_refresh();
        return 0;
    }

    // ------------------------------------------------ the theme

    // Where a setting was made: the first place on the stack that is Lua's.
    static std::string where_of(lua_State* L) {
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "Sl", &ar);
            if (ar.currentline > 0) return std::string(ar.short_src) + ":" + std::to_string(ar.currentline);
        }
        return "script";
    }
    static int theme_name(lua_State* L) {
        const App& a = app(L);
        const std::string& n = a.dark() ? a.cfg_.theme_dark : a.cfg_.theme_light;
        lua_pushlstring(L, n.data(), n.size());
        return 1;
    }
    static int theme_dark(lua_State* L) {
        lua_pushboolean(L, app(L).dark());
        return 1;
    }
    static void push_hex(lua_State* L, const Rgb& c) {
        auto b = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
        char buf[8];
        std::snprintf(buf, sizeof buf, "#%02x%02x%02x", b(c.r), b(c.g), b(c.b));
        lua_pushstring(L, buf);
    }
    // blit.theme.colors(name?) -> {background = "#1c1d21", foreground =, accent =, ..., syntax = function(capture)}
    static int theme_colors(lua_State* L) {
        const App& a = app(L);
        const ThemeColors* tc = &a.cfg_.theme(a.dark());
        if (is_str(L, 1)) {
            const auto it = a.cfg_.themes.find(str_at(L, 1));
            if (it == a.cfg_.themes.end()) return fail("blit.theme.colors: no theme \"%s\"", lua_tostring(L, 1));
            tc = &it->second;
        }
        lua_createtable(L, 0, 16);
        const std::pair<const char*, const Rgb*> all[] = {
            {"background", &tc->background}, {"foreground", &tc->foreground}, {"selection", &tc->selection}, {"cursor", &tc->cursor},
            {"scrollbar", &tc->scrollbar},   {"error", &tc->error},           {"warning", &tc->warning},     {"info", &tc->info},
            {"hint", &tc->hint},             {"muted", &tc->muted},           {"accent", &tc->accent},       {"popup", &tc->popup},
            {"popup_border", &tc->popup_border}};
        for (const auto& [name, c] : all) {
            push_hex(L, *c);
            lua_setfield(L, -2, name);
        }
        lua_createtable(L, 0, static_cast<int>(tc->syntax.size()));
        for (const ThemeColors::Entry& e : tc->syntax) {
            if (!e.has_color) continue;
            push_hex(L, e.color);
            lua_setfield(L, -2, e.capture.c_str());
        }
        lua_setfield(L, -2, "syntax");
        return 1;
    }
    static int theme_list(lua_State* L) {
        const App& a = app(L);
        lua_createtable(L, static_cast<int>(a.cfg_.themes.size()), 0);
        lua_Integer i = 0;
        for (const auto& [name, tc] : a.cfg_.themes) {
            lua_pushlstring(L, name.data(), name.size());
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }
    // blit.theme.add(name, {background =, foreground =, accent =, ..., syntax = {keyword = "#c678dd"}}):
    // a theme (as [themes.NAME] in the settings), the plugin's: gone with it
    static int theme_add(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty() || !lua_istable(L, 2)) return fail("blit.theme.add: a name and the theme's colours are wanted");
        const std::string name(str_at(L, 1));
        if (name.find('.') != std::string::npos) return fail("blit.theme.add: a theme's name has no dots");
        if (opt_put(L, "themes." + name, 2, where_of(L)) < 0) return -1;
        app(L).pick_theme();
        return 0;
    }
    // blit.theme.use(name, "dark" or "light" or nil for both)
    static int theme_use(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.theme.use: a theme's name is wanted");
        const std::string mode = is_str(L, 2) ? std::string(str_at(L, 2)) : std::string();
        if (!mode.empty() && mode != "dark" && mode != "light") return fail("blit.theme.use: the mode is \"dark\" or \"light\" (nil: both)");
        if (!app(L).cfg_.themes.contains(str_at(L, 1))) return fail("blit.theme.use: no theme \"%s\"", lua_tostring(L, 1));
        return opt_put(L, mode.empty() ? std::string("theme") : "theme." + mode, 1, where_of(L));
    }

    // ------------------------------------------------ plugins, at run time

    static int plugin_list(lua_State* L) {
        const App::ScriptUi& s = ui(L);
        lua_createtable(L, static_cast<int>(s.plugins.size()), 0);
        lua_Integer i = 0;
        for (const App::ScriptUi::PluginInfo& p : s.plugins) {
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
        std::string name = is_str(L, i) ? std::string(str_at(L, i)) : owner(L);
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
        if (!app(L).plugins().plugin_load_named(what, as, &err)) {
            lua_pushnil(L);
            lua_pushlstring(L, err.data(), err.size());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }
    static int plugin_name(lua_State* L) {
        const std::string name = owner(L);
        if (name.empty()) return 0;
        lua_pushlstring(L, name.data(), name.size());
        return 1;
    }
    static int plugin_dir(lua_State* L) {
        bool ok = false;
        const std::string name = plugin_named(L, 1, "blit.plugin.dir", &ok);
        if (!ok) return -1;
        const App::ScriptUi::PluginInfo* p = ui(L).plugin(name);
        if (!p) return 0;
        lua_pushlstring(L, p->dir.data(), p->dir.size());
        return 1;
    }
    // blit.plugin.state(defaults?) -> the calling plugin's table, kept across its reloads
    static int plugin_state(lua_State* L) {
        App::ScriptUi& s = ui(L);
        const std::string name = owner(L);
        App::ScriptUi::PluginInfo* p = name.empty() ? nullptr : s.plugin(name);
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
        const std::string name = owner(L);
        App::ScriptUi::PluginInfo* p = name.empty() ? nullptr : s.plugin(name);
        if (!p) return fail("blit.plugin.on_unload: only a plugin is unloaded");
        lua_pushvalue(L, 1);
        p->on_unload.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
        return 0;
    }
};

namespace {


// Calls F, and raises the error it found (once F's variables are gone),
// with the place in the script that called: the first Lua on the stack.
template <int (*F)(lua_State*)>
int api(lua_State* L) {
    const int n = F(L);
    if (n >= 0) return n;
    lua_Debug ar;
    for (int level = 1; lua_getstack(L, level, &ar); ++level) {
        lua_getinfo(L, "Sl", &ar);
        if (ar.currentline > 0) {
            lua_pushfstring(L, "%s:%d: %s", ar.short_src, ar.currentline, g_err);
            return lua_error(L);
        }
    }
    lua_pushstring(L, g_err);
    return lua_error(L);
}

}  // namespace

namespace script {

const luaL_Reg kTop[] = {
    {"notify", api<ScriptApi::notify>},       {"cmd", api<ScriptApi::cmd>}, {"run", api<ScriptApi::run_command>},              {"normal", api<ScriptApi::normal>},
    {"feed", api<ScriptApi::feed>},           {"mode", api<ScriptApi::mode>},            {"count", api<ScriptApi::count>},
    {"map", api<ScriptApi::map_keys>},        {"unmap", api<ScriptApi::unmap_keys>},     {"maps", api<ScriptApi::maps>},
    {"snippet", api<ScriptApi::snippet>},     {"command", api<ScriptApi::command>},     {"delcommand", api<ScriptApi::delcommand>}, {"on", api<ScriptApi::on_events>},
    {"off", api<ScriptApi::off>},             {"group", api<ScriptApi::group>},          {"emit", api<ScriptApi::emit>},
    {"defer", api<ScriptApi::defer>},         {"every", api<ScriptApi::every>},          {"schedule", api<ScriptApi::schedule>},
    {"stop", api<ScriptApi::stop>},           {"system", api<ScriptApi::system>},        {"kill", api<ScriptApi::kill>},
    {"machine", api<ScriptApi::machine>},
    {"buf", api<ScriptApi::buf>},             {"bufs", api<ScriptApi::bufs>},            {"info", api<ScriptApi::info>},
    {"lines", api<ScriptApi::lines>},         {"set_lines", api<ScriptApi::set_lines>},  {"text", api<ScriptApi::text>},
    {"insert", api<ScriptApi::insert>},       {"cursor", api<ScriptApi::cursor>},        {"set_cursor", api<ScriptApi::set_cursor>},
    {"selection", api<ScriptApi::selection>}, {"open", api<ScriptApi::open>},            {"save", api<ScriptApi::save>},
    {"close", api<ScriptApi::close>},         {"workdir", api<ScriptApi::workdir>},      {"set_workdir", api<ScriptApi::set_workdir>},
    {"ns", api<ScriptApi::ns>},               {"mark", api<ScriptApi::mark>},            {"clear_marks", api<ScriptApi::clear_marks>},
    {"messages", api<ScriptApi::messages>},   {"reload", api<ScriptApi::reload>},        {"inspect", api<ScriptApi::inspect>},
    {"split", api<ScriptApi::split>},         {"trim", api<ScriptApi::trim>},            {"plug", api<ScriptApi::plug>},
    {"has", api<ScriptApi::has>},             {"calc", api<ScriptApi::calc>},           {"clipboard_history", api<ScriptApi::clipboard_history>},
    {"_eval", api<ScriptApi::eval>},          {nullptr, nullptr}};
const luaL_Reg kUi[] = {{"float", api<ScriptApi::float_open>}, {"set", api<ScriptApi::float_set>},  {"close", api<ScriptApi::float_close>},
                        {"status", api<ScriptApi::status>},    {"select", api<ScriptApi::ui_select>}, {"input", api<ScriptApi::ui_input>},
                        {nullptr, nullptr}};
const luaL_Reg kFs[] = {{"list", api<ScriptApi::fs_list>},   {"exists", api<ScriptApi::fs_exists>}, {"read", api<ScriptApi::fs_read>},
                        {"write", api<ScriptApi::fs_write>}, {"mkdir", api<ScriptApi::fs_mkdir>},   {nullptr, nullptr}};
const luaL_Reg kBuild[] = {{"add", api<ScriptApi::build_add>},           {"remove", api<ScriptApi::build_remove>}, {"systems", api<ScriptApi::build_list_systems>},
                           {"tasks", api<ScriptApi::build_list_tasks>},  {"run", api<ScriptApi::build_run>},       {"matcher", api<ScriptApi::build_matcher>},
                           {"compile_command", api<ScriptApi::build_compile_command>}, {nullptr, nullptr}};
const luaL_Reg kSerial[] = {{"decoder", api<ScriptApi::serial_decoder>}, {"decoders", api<ScriptApi::serial_decoders>}, {nullptr, nullptr}};
const luaL_Reg kDebug[] = {{"view", api<ScriptApi::debug_view>}, {"views", api<ScriptApi::debug_views>}, {nullptr, nullptr}};
const luaL_Reg kShare[] = {{"start", api<ScriptApi::share_start>}, {"join", api<ScriptApi::share_join>}, {"stop", api<ScriptApi::share_stop>},
                           {"follow", api<ScriptApi::share_follow>}, {"state", api<ScriptApi::share_state>}, {nullptr, nullptr}};
const luaL_Reg kTests[] = {{"add", api<ScriptApi::tests_add>}, {"remove", api<ScriptApi::tests_remove>}, {"runners", api<ScriptApi::tests_runners>}, {nullptr, nullptr}};
const luaL_Reg kVivado[] = {{"explain", api<ScriptApi::vivado_explain>}, {"messages", api<ScriptApi::vivado_list>}, {nullptr, nullptr}};
const luaL_Reg kPane[] = {{"zoom", api<ScriptApi::pane_zoom>}, {"get", api<ScriptApi::pane_get>}, {nullptr, nullptr}};
const luaL_Reg kProject[] = {{"add", api<ScriptApi::project_add>}, {"remove", api<ScriptApi::project_remove>}, {nullptr, nullptr}};
const luaL_Reg kPanel[] = {{"add", api<ScriptApi::panel_add>},         {"set", api<ScriptApi::panel_set>},           {"refresh", api<ScriptApi::panel_refresh>},
                           {"show", api<ScriptApi::panel_show>},       {"hide", api<ScriptApi::panel_hide>},         {"toggle", api<ScriptApi::panel_toggle>},
                           {"visible", api<ScriptApi::panel_visible>}, {"select", api<ScriptApi::panel_select>},     {"selected", api<ScriptApi::panel_selected>},
                           {"badge", api<ScriptApi::panel_badge>},     {"remove", api<ScriptApi::panel_remove>},     {"list", api<ScriptApi::panel_list>},
                           {nullptr, nullptr}};
const luaL_Reg kToolbar[] = {{"add", api<ScriptApi::toolbar_add>}, {"set", api<ScriptApi::toolbar_set>}, {"remove", api<ScriptApi::toolbar_remove>}, {nullptr, nullptr}};
const luaL_Reg kStatus[] = {{"add", api<ScriptApi::status_add>}, {"set", api<ScriptApi::status_set>}, {"remove", api<ScriptApi::status_remove>}, {nullptr, nullptr}};
const luaL_Reg kMenu[] = {{"add", api<ScriptApi::menu_add>},         {"group", api<ScriptApi::menu_group>},
                          {"remove", api<ScriptApi::menu_remove>},   {"context", api<ScriptApi::menu_context>},
                          {"context_remove", api<ScriptApi::menu_context_remove>}, {nullptr, nullptr}};
const luaL_Reg kTheme[] = {{"name", api<ScriptApi::theme_name>}, {"dark", api<ScriptApi::theme_dark>}, {"colors", api<ScriptApi::theme_colors>},
                           {"list", api<ScriptApi::theme_list>}, {"add", api<ScriptApi::theme_add>},   {"use", api<ScriptApi::theme_use>},
                           {nullptr, nullptr}};
const luaL_Reg kSecret[] = {{"get", api<ScriptApi::secret_get>}, {"set", api<ScriptApi::secret_set>}, {"delete", api<ScriptApi::secret_delete>}, {nullptr, nullptr}};
const luaL_Reg kQuickfix[] = {{"get", api<ScriptApi::quickfix_get>}, {"set", api<ScriptApi::quickfix_set>}, {"go", api<ScriptApi::quickfix_go>}, {nullptr, nullptr}};
const luaL_Reg kLayout[] = {{"get", api<ScriptApi::layout_get>}, {"set", api<ScriptApi::layout_set>}, {"equalize", api<ScriptApi::layout_equalize>}, {"save", api<ScriptApi::layout_save>}, {"restore", api<ScriptApi::layout_restore>}, {"names", api<ScriptApi::layout_names>}, {"delete", api<ScriptApi::layout_delete>}, {nullptr, nullptr}};
const luaL_Reg kComplete[] = {{"add", api<ScriptApi::complete_add>}, {"remove", api<ScriptApi::complete_remove>}, {nullptr, nullptr}};
const luaL_Reg kHover[] = {{"add", api<ScriptApi::hover_add>}, {"remove", api<ScriptApi::hover_remove>}, {nullptr, nullptr}};
const luaL_Reg kGit[] = {{"status", api<ScriptApi::git_status>}, {"branches", api<ScriptApi::git_branches>}, {"on", api<ScriptApi::git_on>}, {nullptr, nullptr}};
const luaL_Reg kLsp[] = {{"request", api<ScriptApi::lsp_request>}, {"uri", api<ScriptApi::lsp_uri>}, {nullptr, nullptr}};
const luaL_Reg kDiagnostics[] = {{"get", api<ScriptApi::diagnostics_get>}, {"set", api<ScriptApi::diagnostics_set>}, {"clear", api<ScriptApi::diagnostics_clear>}, {nullptr, nullptr}};
int complete_done(lua_State* L) { return api<ScriptApi::complete_done_impl>(L); }
int hover_done(lua_State* L) { return api<ScriptApi::hover_done_impl>(L); }
const luaL_Reg kDoc[] = {{"_new", api<ScriptApi::doc_new>}, {"show", api<ScriptApi::doc_show>}, {"is_open", api<ScriptApi::doc_is_open>}, {nullptr, nullptr}};
const luaL_Reg kTree[] = {{"decorate", api<ScriptApi::tree_decorate>}, {"clear", api<ScriptApi::tree_clear>},     {"root", api<ScriptApi::tree_root>},
                          {"selected", api<ScriptApi::tree_selected>}, {"refresh", api<ScriptApi::tree_refresh>}, {nullptr, nullptr}};
const luaL_Reg kPlugin[] = {{"list", api<ScriptApi::plugin_list>},     {"reload", api<ScriptApi::plugin_reload>}, {"unload", api<ScriptApi::plugin_unload>},
                            {"load", api<ScriptApi::plugin_load>},     {"name", api<ScriptApi::plugin_name>},     {"dir", api<ScriptApi::plugin_dir>},
                            {"state", api<ScriptApi::plugin_state>},   {"on_unload", api<ScriptApi::plugin_on_unload>},
                            {nullptr, nullptr}};

// Lua of blit's own, run with the table `blit` once it is made.
const char* const kPrelude = R"lua(
local blit = ...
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
-- handle has the command's whole output to read (its close says true); one
-- opened to write runs the command at its close, with what was written as
-- its input. io.read reads nothing: blit's own input is not a script's.
do
  local system, tmpfile = blit.system, io.tmpfile
  local function run(what, cmd, input)
    local ok, r = pcall(system, { "/bin/sh", "-c", cmd }, { stdin = input })
    if ok then return r end
    local m = tostring(r)
    if m:find("did not finish in time", 1, true) then m = what .. ": " .. cmd .. " did not finish in time (it was stopped)" end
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
    return f
  end
  pcall(io.input, "/dev/null")
end
)lua";

void open_api(lua_State* L) { ScriptApi::open_table(L); }

void count_hook(lua_State* L, lua_Debug* ar) { ScriptApi::hook(L, ar); }
void push_json_text(lua_State* L, std::string text) {
    json::Doc doc;
    if (doc.parse(std::move(text))) ScriptApi::push_json(L, doc.root());
    else lua_pushnil(L);
}

}  // namespace script

}  // namespace blit

namespace blit {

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
    // (The template's line for a setting: "-- blit.opt.KEY = VALUE  -- what it is".)
    std::unordered_map<std::string, std::string> about;
    const std::string_view t = init_template();
    for (size_t at = 0; at < t.size();) {
        size_t nl = t.find('\n', at);
        if (nl == std::string_view::npos) nl = t.size();
        const std::string_view line = t.substr(at, nl - at);
        at = nl + 1;
        const size_t k = line.find("blit.opt.");
        if (k == std::string_view::npos) continue;
        size_t e = k + 9;
        while (e < line.size() && (std::isalnum(static_cast<u8>(line[e])) || line[e] == '_' || line[e] == '.')) ++e;
        const std::string key(line.substr(k + 9, e - k - 9));
        const size_t said = line.find("-- ", e);
        if (!key.empty() && said != std::string_view::npos && !about.contains(key)) about[key] = std::string(line.substr(said + 3));
    }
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
    const std::string_view open[] = {"themes", "lsp.servers", "syntax.grammars", "syntax.styles", "format.programs", "remote.hosts", "remote.ports"};
    for (const std::string_view o : open) {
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
        for (const std::string_view o : open) {
            const size_t dot = o.rfind('.');
            const std::string parent = dot == std::string_view::npos ? std::string() : std::string(o.substr(0, dot));
            if (parent == sec) out += "---@field " + std::string(dot == std::string_view::npos ? o : o.substr(dot + 1)) + " table<string, table>\n";
        }
        if (const auto it = sections.find(sec); it != sections.end())
            for (const std::string& name : it->second) {
                const std::string key = sec.empty() ? name : sec + "." + name;
                const ConfigValue v = config_get(defaults, key);
                const char* type = v.kind == ConfigValue::kBool ? "boolean" : v.kind == ConfigValue::kNumber ? "number" : v.kind == ConfigValue::kList ? "string[]" : "string";
                std::string line = "---@field " + name + " " + type;
                if (const auto a = about.find(key); a != about.end()) line += " " + a->second;
                out += line + "\n";
            }
        out += "\n";
        for (const std::string& s : section_names) {
            const std::string parent = s.rfind('.') == std::string::npos ? std::string() : s.substr(0, s.rfind('.'));
            if (parent == sec) write(s);
        }
    };
    write("");
    // The functions: blit.X, and the tables of them (blit.ui.X and the rest).
    out += "---@class blit\n---@field opt blit.opt The settings (Settings shows each, with what it does)\n---@field g table Your own values, kept while blit runs\n"
           "---@field gpu { engines: table<string, string[]>, insns: table<string, string> }\n";
    // (Every table the API has, as open_table makes them: blit.status and
    // blit.panel too, not only some.)
    const std::pair<const char*, const luaL_Reg*> tables[] = {
        {"ui", script::kUi},           {"fs", script::kFs},         {"build", script::kBuild},       {"project", script::kProject}, {"tests", script::kTests},
        {"panel", script::kPanel},     {"toolbar", script::kToolbar}, {"status", script::kStatus},   {"menu", script::kMenu},       {"theme", script::kTheme},
        {"plugin", script::kPlugin},   {"tree", script::kTree},     {"doc", script::kDoc},           {"complete", script::kComplete}, {"hover", script::kHover},
        {"layout", script::kLayout},   {"quickfix", script::kQuickfix}, {"secret", script::kSecret}, {"serial", script::kSerial},   {"debug", script::kDebug},
        {"vivado", script::kVivado},   {"pane", script::kPane},     {"share", script::kShare}};
    // The functions whose arguments are worth spelling out (as docs/plugins.md
    // gives them); the rest take anything.
    static const std::map<std::string, std::string, std::less<>> kSigs = {
        {"command", "fun(name: string, run: string|fun(args: { args: string, fargs: string[], bang: boolean, line1: integer, line2: integer }), opts?: { nargs?: string|integer, bang?: boolean, range?: boolean, desc?: string, title?: string })"},
        {"notify", "fun(text: string, level?: \"info\"|\"warn\"|\"error\")"},
        {"system", "fun(argv: string[], opts?: { cwd?: string, stdin?: string, env?: table<string, string>, host?: string, timeout?: number, stdout?: fun(text: string), stderr?: fun(text: string), show?: boolean }, on_exit?: fun(r: { code: integer, stdout: string, stderr: string })): { code: integer, stdout: string, stderr: string }|integer"},
        {"run", "fun(name: string): boolean"},
        {"project.add", "fun(name: string, spec: { description?: string, fields?: { key: string, label?: string, kind?: \"text\"|\"switch\"|\"choice\"|\"libraries\", choices?: string[], default?: string|boolean, when?: table }[], create: fun(dir: string, values: table<string, string|boolean>): string?, string?, build?: string, test?: string })"},
        {"project.remove", "fun(name: string)"},
        {"status.add", "fun(id: string, item: string|{ text: string, ink?: string, side?: \"left\"|\"right\", priority?: integer, run?: fun() })"},
        {"status.set", "fun(id: string, item: string|{ text?: string, ink?: string, side?: \"left\"|\"right\", priority?: integer, run?: fun() })"},
        {"status.remove", "fun(id: string)"},
        {"ui.status", "fun(text: string)"},
    };
    auto sig = [&](const std::string& name) {
        const auto it = kSigs.find(name);
        return it == kSigs.end() ? std::string("fun(...): any") : it->second;
    };
    for (const auto& [name, funcs] : tables) out += std::string("---@field ") + name + " blit." + name + "\n";
    for (const luaL_Reg* r = script::kTop; r->name; ++r)
        if (r->name[0] != '_') out += std::string("---@field ") + r->name + " " + sig(r->name) + "\n";
    out += "blit = {}\n\n";
    for (const auto& [name, funcs] : tables) {
        out += std::string("---@class blit.") + name + "\n";
        for (const luaL_Reg* r = funcs; r->name; ++r)
            if (r->name[0] != '_') out += std::string("---@field ") + r->name + " " + sig(std::string(name) + "." + r->name) + "\n";
        out += "\n";
    }
    return out;
}

}  // namespace blit

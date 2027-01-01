// blit.store and blit.db: what a script keeps between runs, values by name
// and SQLite tables of its own. Each plugin's are a database of its own
// (scriptstore.hpp), as are init.lua's and those of a project's own
// .blit/init.lua, each kept under script.storage_mb.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "luabuffer.hpp"
#include "luapack.hpp"
#include "scriptstore.hpp"

namespace blit {

namespace {
struct StoreLua;
}  // namespace

template <>
struct ScriptApi::Area<StoreLua> : ScriptApi {
    using End = StateGuest::End;

    // The caller's own, opened when first asked for; null once fail() has said why.
    static ScriptStore* store(lua_State* L, const char* what) {
        App& a = app(L);
        const std::string who = plugin_of(L), project = who.empty() ? project_of(L) : std::string();
        const std::string name = script_store_name(who);
        const u64 cap = static_cast<u64>(a.cfg_.script_storage_mb) << 20;
        std::shared_ptr<ScriptStore>& s = ui(L).stores[project.empty() ? name : "project:" + project];
        if (!s) {
            std::string why, note;
            s = ScriptStore::open(a.script_store_path(name, project), cap, &why, &note);
            if (!note.empty()) a.notify(std::string(what) + ": " + note, script::kError);
            if (!s) return fail("%s: %s", what, why.c_str()), nullptr;
        }
        s->cap(cap);  // (the setting as it is now)
        return s.get();
    }

    static std::string whose(lua_State* L) {
        const std::string who = plugin_of(L);
        return !who.empty() ? "the plugin " + who + "'s" : !project_of(L).empty() ? "this project's" : "init.lua's";
    }

    static int not_done(lua_State* L, const char* what, End e, const std::string& why) {
        if (e == End::kFull) return fail("%s: %s storage is full (%d MB: script.storage_mb)", what, whose(L).c_str(), app(L).cfg_.script_storage_mb);
        if (e == End::kStopped) return fail("%s: stopped, it took longer than %s", what, ui(L).limit);
        return fail("%s: %s", what, why.c_str());
    }

    // ------------------------------------------------ blit.store
    // blit.store.get(key [, default]) -> the value kept, or the default (nil)
    static int get(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.store.get: a key (text) is wanted");
        ScriptStore* s = store(L, "blit.store.get");
        if (!s) return -1;
        const std::optional<std::string> bytes = s->get(str_at(L, 1));
        if (bytes && lua_unpack(L, *bytes)) return 1;
        lua_settop(L, 2);
        return 1;
    }

    // blit.store.set(key, value): kept until it is set again (nil: no more)
    static int set(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.store.set: a key (text) and its value are wanted");
        if (lua_isnoneornil(L, 2)) return remove_as(L, "blit.store.set") < 0 ? -1 : 0;
        std::string bytes, why;
        if (!lua_pack(L, 2, &bytes, &why)) return fail("blit.store.set: %s cannot be kept (numbers, text, booleans, buffers and tables of them can)", why.c_str());
        ScriptStore* s = store(L, "blit.store.set");
        if (!s) return -1;
        const End e = s->set(str_at(L, 1), bytes, &why);
        return e == End::kDone ? 0 : not_done(L, "blit.store.set", e, why);
    }

    // blit.store.delete(key) -> whether there was one
    static int remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.store.delete: a key (text) is wanted");
        return remove_as(L, "blit.store.delete");
    }
    static int remove_as(lua_State* L, const char* what) {
        ScriptStore* s = store(L, what);
        if (!s) return -1;
        bool had = false;
        std::string why;
        const End e = s->remove(str_at(L, 1), &had, &why);
        if (e != End::kDone) return not_done(L, what, e, why);
        lua_pushboolean(L, had);
        return 1;
    }

    // blit.store.keys() -> every key, in order
    static int keys(lua_State* L) {
        ScriptStore* s = store(L, "blit.store.keys");
        if (!s) return -1;
        const std::vector<std::string> all = s->keys();
        lua_createtable(L, static_cast<int>(all.size()), 0);
        for (size_t i = 0; i < all.size(); ++i) {
            lua_pushlstring(L, all[i].data(), all[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    // blit.store.clear(): every value and every table of blit.db's let go
    static int clear(lua_State* L) {
        ScriptStore* s = store(L, "blit.store.clear");
        std::string why;
        if (!s) return -1;
        return s->clear(&why) ? 0 : fail("blit.store.clear: %s", why.c_str());
    }

    // blit.store.usage() -> {used =, limit =}: bytes on disk, the tables' too
    static int usage(lua_State* L) {
        ScriptStore* s = store(L, "blit.store.usage");
        if (!s) return -1;
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, static_cast<lua_Integer>(s->used()));
        lua_setfield(L, -2, "used");
        lua_pushinteger(L, static_cast<lua_Integer>(s->cap()));
        lua_setfield(L, -2, "limit");
        return 1;
    }

    // ------------------------------------------------ blit.db
    static bool sql_value(lua_State* L, int i, StateValue* v) {
        switch (lua_type(L, i)) {
            case LUA_TNIL: *v = StateValue(); return true;
            case LUA_TBOOLEAN: *v = StateValue(static_cast<i64>(lua_toboolean(L, i))); return true;
            case LUA_TNUMBER:
                if (lua_isinteger(L, i)) *v = StateValue(static_cast<i64>(lua_tointeger(L, i)));
                else *v = StateValue(static_cast<double>(lua_tonumber(L, i)));
                return true;
            case LUA_TSTRING: *v = StateValue(str_at(L, i)); return true;
            default:
                if (const LuaBuf* b = script::buf_at(L, i)) return *v = StateValue::blob(std::string_view(b->data(), b->bytes())), true;
                return false;
        }
    }

    static void push_value(lua_State* L, const StateValue& v) {
        switch (v.kind) {
            case StateValue::kNull: return lua_pushnil(L);
            case StateValue::kInt: return lua_pushinteger(L, static_cast<lua_Integer>(v.i));
            case StateValue::kReal: return lua_pushnumber(L, v.r);
            case StateValue::kText: case StateValue::kBlob: lua_pushlstring(L, v.s.data(), v.s.size()); return;
        }
    }

    // The SQL and the values given with it (sql, a, b, ...: its ?s; or sql,
    // {name = a}: its :names), run. False once fail() has said why.
    static bool ask(lua_State* L, const char* what, StateGuest& g) {
        if (!is_str(L, 1)) return fail("%s: SQL is wanted", what), false;
        g.sql = std::string(str_at(L, 1));
        const int top = lua_gettop(L);
        if (top == 2 && lua_istable(L, 2)) {
            lua_pushnil(L);
            while (lua_next(L, 2)) {
                StateValue v;
                if (lua_type(L, -2) != LUA_TSTRING) return fail("%s: a table of values has their names as keys (:name in the SQL); without names, give them one after another", what), false;
                if (!sql_value(L, -1, &v)) return fail("%s: the value of %s is a %s (numbers, text, booleans, nil and buffers can be given)", what, lua_tostring(L, -2), luaL_typename(L, -1)), false;
                g.named.emplace_back(std::string(str_at(L, -2)), std::move(v));
                lua_pop(L, 1);
            }
        } else {
            for (int i = 2; i <= top; ++i) {
                StateValue v;
                if (!sql_value(L, i, &v)) return fail("%s: value %d is a %s (numbers, text, booleans, nil and buffers can be given)", what, i - 1, luaL_typename(L, i)), false;
                g.args.push_back(std::move(v));
            }
        }
        ScriptStore* s = store(L, what);
        if (!s) return false;
        g.until = ui(L).deadline;
        std::string why;
        const End e = s->ask(g, &why);
        if (e == End::kDone) return true;
        return not_done(L, what, e, why), false;
    }

    // (What there was of it is let go first, so that the script can go on.)
    static int too_much(lua_State* L, const char* what) {
        lua_settop(L, 0);
        lua_gc(L, LUA_GCCOLLECT);
        return fail("%s: the answer does not fit in script.memory_mb (%zu MB): ask for less of it", what, ui(L).mem_limit >> 20);
    }

    // blit.db.exec(sql, ...) -> rows changed, the last row's id
    static int exec(lua_State* L) {
        StateGuest g;
        if (!ask(L, "blit.db.exec", g)) return -1;
        lua_pushinteger(L, static_cast<lua_Integer>(g.changes));
        lua_pushinteger(L, static_cast<lua_Integer>(g.last_id));
        return 2;
    }

    // blit.db.query(sql, ...) -> {{column = value, ...}, ...}; blit.db.row(sql, ...) -> the first of them, or nil
    static int rows(lua_State* L, const char* what, bool one) {
        const App::ScriptUi& s = ui(L);
        StateGuest g;
        std::vector<std::string> names;
        lua_Integer n = 0;
        bool full = false;
        lua_newtable(L);
        const int into = luaL_ref(L, LUA_REGISTRYINDEX);  // (off the stack: `ask` counts its arguments there)
        g.columns = [&](const std::vector<std::string>& c) { names = c; };
        g.row = [&](const StateRow& r) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, into);
            lua_createtable(L, 0, static_cast<int>(r.size()));
            for (size_t c = 0; c < r.size(); ++c) {
                lua_pushlstring(L, names[c].data(), names[c].size());
                push_value(L, r[c]);
                lua_rawset(L, -3);
            }
            lua_rawseti(L, -2, ++n);
            lua_pop(L, 1);
            full = s.mem_limit && s.mem_used > s.mem_limit;
            return !full && !one;
        };
        const bool ok = ask(L, what, g);
        lua_rawgeti(L, LUA_REGISTRYINDEX, into);
        luaL_unref(L, LUA_REGISTRYINDEX, into);
        if (!ok) return -1;
        if (full) return too_much(L, what);
        if (one) lua_rawgeti(L, -1, 1);
        return 1;
    }
    static int query(lua_State* L) { return rows(L, "blit.db.query", false); }
    static int row(lua_State* L) { return rows(L, "blit.db.row", true); }

    // blit.db.columns(sql, ...) -> {column = a buffer of f64, ...}: no row
    // is a table of its own, so a million are no trouble. Null is not a number.
    static int columns(lua_State* L) {
        constexpr const char* kWhat = "blit.db.columns";
        const App::ScriptUi& s = ui(L);
        StateGuest g;
        std::vector<std::string> names, got;
        std::string wrong;
        u64 bytes = 0;
        bool full = false;
        g.columns = [&](const std::vector<std::string>& c) { names = c, got.assign(c.size(), {}); };
        g.row = [&](const StateRow& r) {
            for (size_t c = 0; c < r.size(); ++c) {
                if (r[c].kind == StateValue::kText || r[c].kind == StateValue::kBlob) return wrong = names[c], false;
                const double v = r[c].kind == StateValue::kNull ? std::nan("") : r[c].kind == StateValue::kInt ? static_cast<double>(r[c].i) : r[c].r;
                got[c].append(reinterpret_cast<const char*>(&v), sizeof v);
            }
            bytes += r.size() * sizeof(double);
            if (bytes % (1u << 20) < r.size() * sizeof(double)) full = !script::buf_room(L, s, bytes);
            return !full;
        };
        if (!ask(L, kWhat, g)) return -1;
        if (!wrong.empty()) return fail("%s: the column %s has text in it, and only numbers go in a buffer", kWhat, wrong.c_str());
        if (full || !script::buf_room(L, s, bytes)) return got.clear(), too_much(L, kWhat);
        lua_createtable(L, 0, static_cast<int>(names.size()));
        for (size_t c = 0; c < names.size(); ++c) {
            lua_pushlstring(L, names[c].data(), names[c].size());
            script::push_buf(L, NumType::kF64, std::move(got[c]));
            lua_rawset(L, -3);
        }
        return 1;
    }

    // _begin() -> a transaction's number; _end(number, keep): kept, or undone (which says nothing of what goes wrong)
    static int begin(lua_State* L) {
        ScriptStore* s = store(L, "blit.db.transaction");
        std::string why;
        if (!s) return -1;
        const u64 id = s->begin(&why);
        if (!id) return fail("blit.db.transaction: %s", why.c_str());
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }
    static int end(lua_State* L) {
        ScriptStore* s = store(L, "blit.db.transaction");
        i64 id = 0;
        std::string why;
        if (!s) return -1;
        const bool keep = lua_toboolean(L, 2);
        if (!int_at(L, 1, &id) || s->end(static_cast<u64>(id), keep, &why) || !keep) return 0;
        return fail("blit.db.transaction: undone: %s", why.c_str());
    }
};

namespace {
using Api = ScriptApi::Area<StoreLua>;
const luaL_Reg kStore[] = {{"get", api<Api::get>},     {"set", api<Api::set>},     {"delete", api<Api::remove>}, {"keys", api<Api::keys>},
                           {"clear", api<Api::clear>}, {"usage", api<Api::usage>}, {nullptr, nullptr}};
const luaL_Reg kDb[] = {{"exec", api<Api::exec>},       {"query", api<Api::query>},  {"row", api<Api::row>},
                        {"columns", api<Api::columns>}, {"_begin", api<Api::begin>}, {"_end", api<Api::end>}, {nullptr, nullptr}};

const LuaDocs kStoreDocs{
    "Values kept between runs, each plugin's its own ([Values and tables that are kept](plugins.md#values-and-tables-that-are-kept)).",
    {
        {"get", "fun(key: string, default?: any): any",
         "The value kept under a key, or `default` when there is none."},
        {"set", "fun(key: string, value: any)",
         "Keeps a value under a key."},
        {"delete", "fun(key: string): boolean",
         "Forgets a key. False when it was not there."},
        {"keys", "fun(): string[]",
         "Every key there is."},
        {"clear", "fun()",
         "Forgets every key."},
        {"usage", "fun(): { used: integer, limit: integer }",
         "The bytes the plugin keeps on disk, and the most it may."},
    }};
const LuaDocs kDbDocs{
    "SQLite tables of the plugin's own, kept the same way ([Values and tables that are kept](plugins.md#values-and-tables-that-are-kept)).",
    {
        {"exec", "fun(sql: string, ...: any): integer, integer",
         "Runs a statement, with a value for each `?`, and gives the rows it changed and the last one's id."},
        {"query", "fun(sql: string, ...: any): table<string, any>[]",
         "The rows of a query, each a table by its columns' names."},
        {"row", "fun(sql: string, ...: any): table<string, any>?",
         "The first row of a query, or nil."},
        {"columns", "fun(sql: string, ...: any): table<string, blit.Buffer>",
         "A query's numbers as a buffer for each column, for `blit.plot`."},
        {"transaction", "fun(fn: fun(...): any, ...: any): any",
         "Calls a function whose changes are kept all together, or not at all when it fails."},
    }};
}  // namespace

BLIT_LUA(store, 3100, kStore, kStoreDocs)
BLIT_LUA(db, 3200, kDb, kDbDocs)

namespace script {

// (Run with the table `blit`, its lines left out: open_table, luaapi.cpp.)
extern const char* const kStoreLua = R"lua(
local blit = ...
local D = blit.db
local begin, finish = D._begin, D._end
local setmetatable, error, type = setmetatable, error, type

-- All that fn does or none of it: undone by an error in it (which goes on),
-- a task's cancelling, or blit stopping it.
local guard = { __close = function(g) if not g.over then finish(g.id, false) end end }
local function kept(g, ...)
  g.over = true
  finish(g.id, true)
  return ...
end
function D.transaction(fn, ...)
  if type(fn) ~= "function" then error("blit.db.transaction: a function is wanted", 2) end
  local g <close> = setmetatable({ id = begin() }, guard)
  return kept(g, fn(...))
end
)lua";

}  // namespace script

}  // namespace blit

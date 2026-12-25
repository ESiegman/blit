// A folder's own language server settings read from its .blit/init.lua or
// local.lua, in a Lua of their own (folderopts.hpp).
#include "folderopts.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "luavalues.hpp"

namespace blit {

namespace {

using script::str_at;
using script::toml_of;

constexpr size_t kMemoryLimit = 8u << 20;  // (bytes the script's Lua may hold)
constexpr int kHookEvery = 1000;           // (instructions between two looks at the count)
constexpr u64 kMaxTicks = 5000;            // (so about five million instructions in all)

struct Reader {
    std::vector<ConfigSetting> out;
    std::string from;
    size_t used = 0;
    u64 ticks = 0;
    int values = LUA_NOREF;  // (a table in the registry: each setting's Lua value, by its name, read back by blit.opt)
};

Reader& reader(lua_State* L) { return **static_cast<Reader**>(lua_getextraspace(L)); }

// Lua's memory, counted and held under kMemoryLimit.
void* limited_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    Reader& r = *static_cast<Reader*>(ud);
    const size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        r.used -= old;
        std::free(ptr);
        return nullptr;
    }
    if (r.used - old + nsize > kMemoryLimit) return nullptr;
    void* p = std::realloc(ptr, nsize);
    if (p) r.used = r.used - old + nsize;
    return p;
}

void count_hook(lua_State* L, lua_Debug*) {
    if (++reader(L).ticks <= kMaxTicks) return;
    // From now on at every instruction, as luaapi.cpp's hook: a pcall that
    // catches this is left at its very next instruction, however many the
    // script has round its loop.
    lua_sethook(L, count_hook, LUA_MASKCOUNT, 1);
    luaL_error(L, "the script ran too long");
}

// Where the assignment is: the file and the first line on the stack that is Lua's.
std::string where_set(lua_State* L) {
    lua_Debug ar;
    for (int level = 1; lua_getstack(L, level, &ar); ++level) {
        lua_getinfo(L, "l", &ar);
        if (ar.currentline > 0) return reader(L).from + ":" + std::to_string(ar.currentline);
    }
    return reader(L).from;
}

// A setting set, as luaapi.cpp's opt_put: a table of fields (not a list)
// sets each by its name under this one. Only lsp.* is kept. (-1: what is
// wrong in *why, raised by the caller once nothing of C++'s is left to
// unwind.)
int opt_put(lua_State* L, const std::string& key, int value, const std::string& where, std::string* why, int depth = 0) {
    if (depth > 16 || !lua_checkstack(L, 8)) return *why = key + ": settings are nested too deeply", -1;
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
                if (opt_put(L, sub, -1, where, why, depth + 1) < 0) return -1;
                lua_pop(L, 1);
            }
            return 0;
        }
    }
    std::string text;
    if (!toml_of(L, value, &text)) return *why = key + ": a setting is true or false, a number, a string or a list of strings", -1;
    Reader& r = reader(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, r.values);
    lua_pushlstring(L, key.data(), key.size());
    lua_pushvalue(L, value);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    if (key.starts_with("lsp.")) r.out.push_back({key, std::move(text), where});
    return 0;
}

bool opt_is_key(std::string_view key) {
    for (const char* k : config_keys())
        if (key == k) return true;
    return false;
}

void push_section(lua_State* L, const std::string& prefix);

// The setting's whole name: the section's (the upvalue), a dot, the field's.
std::string opt_name(lua_State* L, int field) {
    const std::string_view prefix = str_at(L, lua_upvalueindex(1));
    lua_pushvalue(L, field);
    std::string name = (prefix.empty() ? std::string() : std::string(prefix) + ".") + std::string(str_at(L, -1));
    lua_pop(L, 1);
    return name;
}

// blit.opt.NAME read: what this script set it to; else nil for a setting,
// and a section's table for anything else (lsp.servers.NAME and the like).
int opt_index(lua_State* L) {
    if (lua_type(L, 2) != LUA_TSTRING && lua_type(L, 2) != LUA_TNUMBER) return 0;
    const std::string key = opt_name(L, 2);
    lua_rawgeti(L, LUA_REGISTRYINDEX, reader(L).values);
    lua_pushlstring(L, key.data(), key.size());
    if (lua_rawget(L, -2) != LUA_TNIL) return 1;
    lua_pop(L, 2);
    if (opt_is_key(key)) lua_pushnil(L);
    else push_section(L, key);
    return 1;
}

int opt_newindex(lua_State* L) {
    if (lua_type(L, 2) != LUA_TSTRING) return luaL_error(L, "blit.opt: a setting's name is a string");
    char said[512] = "";
    {
        std::string why;
        if (opt_put(L, opt_name(L, 2), 3, where_set(L), &why) < 0) std::snprintf(said, sizeof said, "%s", why.c_str());
    }
    if (*said) return luaL_error(L, "%s", said);
    return 0;
}

void push_section(lua_State* L, const std::string& prefix) {
    lua_newtable(L);
    lua_createtable(L, 0, 2);
    lua_pushlstring(L, prefix.data(), prefix.size());
    lua_pushcclosure(L, opt_index, 1);
    lua_setfield(L, -2, "__index");
    lua_pushlstring(L, prefix.data(), prefix.size());
    lua_pushcclosure(L, opt_newindex, 1);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
}

// The stub every other blit.* is: indexed, itself; set, nothing; called, nil.
int stub_index(lua_State* L) {
    lua_pushvalue(L, lua_upvalueindex(1));
    return 1;
}
int stub_nothing(lua_State*) { return 0; }

}  // namespace

std::vector<ConfigSetting> folder_lsp_settings(std::string_view lua_text, const std::string& from, std::string* err) {
    Reader r;
    r.from = from;
    lua_State* L = lua_newstate(limited_alloc, &r, 0x5eed);
    if (!L) {
        if (err) *err = "no memory for the script";
        return {};
    }
    Reader* rp = &r;
    std::memcpy(lua_getextraspace(L), &rp, sizeof rp);
    std::string failed;
    // (Opened inside a protected call: running out of memory there is an
    // error said, not the end of blit.)
    lua_pushcfunction(L, [](lua_State* S) -> int {
        luaL_openselectedlibs(S, LUA_GLIBK | LUA_STRLIBK | LUA_TABLIBK | LUA_MATHLIBK, 0);
        for (const char* gone : {"dofile", "loadfile", "load", "require", "print"}) {
            lua_pushnil(S);
            lua_setglobal(S, gone);
        }
        lua_newtable(S);
        reader(S).values = luaL_ref(S, LUA_REGISTRYINDEX);
        // The stub, its own __index's upvalue.
        lua_newtable(S);
        lua_createtable(S, 0, 3);
        lua_pushvalue(S, -2);
        lua_pushcclosure(S, stub_index, 1);
        lua_setfield(S, -2, "__index");
        lua_pushcfunction(S, stub_nothing);
        lua_setfield(S, -2, "__newindex");
        lua_pushcfunction(S, stub_nothing);
        lua_setfield(S, -2, "__call");
        lua_pushvalue(S, -1);
        lua_setmetatable(S, -3);  // (stub's metatable; it is on top)
        // blit: opt, and the stub's metatable for the rest.
        lua_newtable(S);
        push_section(S, "");
        lua_setfield(S, -2, "opt");
        lua_pushvalue(S, -2);
        lua_setmetatable(S, -2);
        lua_setglobal(S, "blit");
        lua_pop(S, 2);
        return 0;
    });
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        failed = lua_isstring(L, -1) ? lua_tostring(L, -1) : "the script could not start";
    } else {
        lua_sethook(L, count_hook, LUA_MASKCOUNT, kHookEvery);
        const std::string name = "@" + from;
        int status = luaL_loadbufferx(L, lua_text.data(), lua_text.size(), name.c_str(), "t");
        if (status == LUA_OK) status = lua_pcall(L, 0, 0, 0);
        if (status != LUA_OK) failed = lua_isstring(L, -1) ? lua_tostring(L, -1) : "the script failed";
    }
    lua_close(L);
    if (err) *err = failed;
    return std::move(r.out);
}

}  // namespace blit

// blit.json: JSON as Lua's values and back, for scripts that talk to tools
// and servers.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

namespace blit {

namespace {
struct JsonLua;
}  // namespace

template <>
struct ScriptApi::Area<JsonLua> : ScriptApi {
    // blit.json.encode(value) -> its JSON, or nil and why not
    static int encode(lua_State* L) {
        luaL_checkany(L, 1);
        std::string out;
        lua_settop(L, 1);
        if (json_of(L, 1, out)) return lua_pushlstring(L, out.data(), out.size()), 1;
        lua_settop(L, 1);
        lua_pushnil(L);
        lua_pushliteral(L, "JSON cannot say it: it has a function in it, a table with both names and numbers for keys (or with holes), a number that is not finite, or a table inside itself");
        return 2;
    }

    // blit.json.decode(text, nulls?) -> the value, or nil and where it stops being JSON
    static int decode(lua_State* L) {
        size_t n = 0;
        const char* const text = luaL_checklstring(L, 1, &n);
        const bool nulls = lua_toboolean(L, 2);
        json::Doc doc;
        if (doc.parse(std::string(text, n))) return push_json(L, doc.root(), 0, true, nulls), 1;
        const std::string why = "not JSON: " + doc.error_where();
        lua_pushnil(L);
        lua_pushlstring(L, why.data(), why.size());
        return 2;
    }

    // blit.json.array(t?) -> t, written [] and not {} while it is empty
    static int array(lua_State* L) {
        if (lua_isnoneornil(L, 1)) lua_settop(L, 0), lua_newtable(L);
        luaL_checktype(L, 1, LUA_TTABLE);
        lua_settop(L, 1);
        json_list(L);
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<JsonLua>;
const luaL_Reg kJson[] = {{"encode", api<Api::encode>}, {"decode", api<Api::decode>}, {"array", api<Api::array>}, {nullptr, nullptr}};

const LuaDocs kJsonDocs{
    "JSON text as Lua's values, and back.",
    {
        {"encode", "fun(value: any): string?, string?",
         "A value as JSON, on one line, or nil and why it cannot be. A table with the keys 1 to n is a list; any other, an empty one too, is an object."},
        {"decode", "fun(text: string, nulls?: boolean): any, string?",
         "The value of a JSON text, or nil and where it stops being JSON. A null is nil, so it leaves no trace in a table; with `nulls` it is `blit.json.null`, and `encode` writes it back."},
        {"array", "fun(t?: table): table",
         "Marks a table (a new one, if none is given) as a list, so that `encode` writes `[]` for it when it is empty. The lists `decode` gives are marked already. It takes the place of the table's metatable."},
        {"null", "lightuserdata",
         "JSON's null, for a table that has to keep one: `{ parent = blit.json.null }`. Lua takes it for true, so compare with it."},
    }};
}  // namespace

BLIT_LUA(json, 2420, kJson, kJsonDocs)

}  // namespace blit

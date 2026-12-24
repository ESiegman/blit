// blit.debug: views of a debug session a plugin adds.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

namespace blit {

namespace {
struct DebugLua;
}  // namespace

template <>
struct ScriptApi::Area<DebugLua> : ScriptApi {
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
        for (ScriptUi::DebugView& d : s.debug_views)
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
        for (const ScriptUi::DebugView& d : ui(L).debug_views) {
            lua_pushlstring(L, d.type.data(), d.type.size());
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<DebugLua>;
const luaL_Reg kDebug[] = {{"view", api<Api::debug_view>}, {"views", api<Api::debug_views>}, {nullptr, nullptr}};

const LuaDocs kDebugDocs{
    "Views of a debugged program's values ([Debugging](debug-and-profile.md#debugging)).",
    {
        {"view", "fun(type: string, fn: fun(value: table): string|table)",
         "Shows the values of a type a way of your own: given a value (`name`, `type`, `value`, `address`, `members`, `fields`), the function gives text, or a table with `kind` `table`, `plot`, `text` or `tree`."},
        {"views", "fun(): string[]",
         "The types given a view."},
    }};
}  // namespace

BLIT_LUA(debug, 2000, kDebug, kDebugDocs)

}  // namespace blit

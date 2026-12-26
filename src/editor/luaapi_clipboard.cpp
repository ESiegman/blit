// blit.clipboard: the system's clipboard, read and set by a script.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "app.hpp"

namespace blit {

namespace {
struct ClipboardLua;
}  // namespace

template <>
struct ScriptApi::Area<ClipboardLua> : ScriptApi {
    // blit.clipboard.set(text): copied, and first in the clipboard's history as any copy is
    static int set(lua_State* L) {
        size_t n = 0;
        const char* const text = luaL_checklstring(L, 1, &n);
        app(L).clip_set(std::string(text, n));
        return 0;
    }

    // blit.clipboard.get() -> its text ("" when it has none)
    static int get(lua_State* L) {
        const std::string text = app(L).clip_get();
        lua_pushlstring(L, text.data(), text.size());
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<ClipboardLua>;
const luaL_Reg kClipboard[] = {{"set", api<Api::set>}, {"get", api<Api::get>}, {nullptr, nullptr}};

const LuaDocs kClipboardDocs{
    "The system's clipboard. What was copied before: `blit.clipboard_history()`.",
    {
        {"set", "fun(text: string)",
         "Copies a text, as if you had: it is in the clipboard history too."},
        {"get", "fun(): string",
         "The text on the clipboard, or an empty one."},
    }};
}  // namespace

BLIT_LUA(clipboard, 2440, kClipboard, kClipboardDocs)

}  // namespace blit

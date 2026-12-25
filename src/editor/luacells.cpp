// blit --lua-cells PROGRAM: a note's Lua cells (luakernel.hpp).
#include <csignal>
#include <cstdio>

#include <lua.hpp>

#include "luakernel.hpp"

namespace blit {

namespace {
volatile std::sig_atomic_t stop_asked = 0;

// Looked at every so many steps, in every coroutine: what Ctrl+C asked for.
void look(lua_State* L, lua_Debug*) {
    if (!stop_asked) return;
    stop_asked = 0;
    luaL_error(L, "interrupted");
}
}  // namespace

int lua_cells_main(const char* program) {
    lua_State* const L = luaL_newstate();
    if (!L) return 1;
    luaL_openlibs(L);
    std::signal(SIGINT, [](int) { stop_asked = 1; });
    lua_sethook(L, look, LUA_MASKCOUNT, 10000);
    if (luaL_loadstring(L, program) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(L, -1));
        lua_close(L);
        return 1;
    }
    lua_close(L);
    return 0;
}

}  // namespace blit

#pragma once
// What App's scripting code shares (src/app/applua.cpp runs the scripts,
// src/editor/luaapi*.cpp is what they can call): the App a Lua state is
// of, and the API put into a state. Lua's helpers are in luavalues.hpp,
// which has nothing of App's; the state and the events, which the rest of
// App uses too, are in src/editor/scripthooks.hpp, which has no Lua.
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
#include "luadebug.hpp"
#include "luavalues.hpp"
#include "scripthooks.hpp"
#include "utf8.hpp"

namespace blit {


// The functions Lua calls (a friend of App's; src/editor/luaapi.cpp).
struct ScriptApi;


namespace script {


inline App* app_of(lua_State* L) { return *static_cast<App**>(lua_getextraspace(L)); }

inline int traceback(lua_State* L) {
    const char* msg = lua_tostring(L, 1);
    if (!msg) msg = lua_type(L, 1) == LUA_TNIL ? "error (nil)" : "error (not a string)";
    luaL_traceback(L, L, msg, 1);
    return 1;
}


// The API, put into a Lua state: the table `blit` (its own functions,
// blit.opt, and every area's table: BLIT_LUA, src/editor/luaapi.hpp) left
// on the stack, print and os.exit made blit's; and the hook that stops a
// script that runs too long (src/editor/luaapi.cpp).
void open_api(lua_State* L);
void count_hook(lua_State* L, lua_Debug* ar);
// The hook set on a state: every so many instructions, for the time and the
// memory; every line and call too while the scripts are debugged and there
// is something to stop at (luadebug.hpp).
void hook_set(lua_State* L);
// What a script that went past script.memory_mb is told, after "stopped: "
// (the plugin named, when it was one's): applua.cpp.
std::string script_memory_said(const ScriptUi& s, const std::string& who);
// JSON text as a Lua value, on the stack (nil: null, or not JSON). (luaapi.cpp)
void push_json_text(lua_State* L, std::string text);

}  // namespace script

}  // namespace blit

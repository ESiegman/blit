#pragma once
// A Lua value as bytes, to be kept (blit.store), and back exactly as it was:
// whole and fractional numbers apart, text of any bytes, tables with keys
// of any kind, buffers of numbers (luabuffer.hpp).
#include <string>
#include <string_view>

struct lua_State;

namespace blit {

// The value at i put after `out`. False, and why, for what cannot be kept: a
// function, a coroutine, another library's userdata, a table inside itself
// (or more than 64 deep). Metatables are not kept.
bool lua_pack(lua_State* L, int i, std::string* out, std::string* why);

// The value put on the stack; false (and nothing put there) for bytes that
// are not one whole value.
bool lua_unpack(lua_State* L, std::string_view bytes);

}  // namespace blit

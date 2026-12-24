#pragma once
// blit.buffer's value as Lua holds it: a userdata over numbers (numbuf.hpp)
// it shares with other slices of them and with whoever plots them. What
// scripts do with one is in luaapi_buffer.cpp; the other areas (blit.db,
// blit.store, blit.pipe) take and give them through these.
#include <algorithm>
#include <memory>
#include <new>

#include "luavalues.hpp"
#include "numbuf.hpp"
#include "numplot.hpp"

namespace blit {

struct LuaBuf {
    static constexpr const char* kName = "blit.Buffer";  // (its metatable, in the registry)
    std::shared_ptr<NumBuf> of;
    size_t at = 0, n = 0;  // a slice: from here, so many
    bool whole = true;     // or all there are, however many they become

    size_t size() const { return whole ? of->size() : std::min(n, of->size() - std::min(at, of->size())); }
    const char* data() const { return of->data() + at * num_size(of->type()); }
    size_t bytes() const { return size() * num_size(of->type()); }
    NumSpan span() const { return of->span(at, size()); }
};

namespace script {

// The buffer at i, or null for any other value.
inline LuaBuf* buf_at(lua_State* L, int i) {
    LuaBuf* b = static_cast<LuaBuf*>(luaL_testudata(L, i, LuaBuf::kName));
    return b && b->of ? b : nullptr;
}

inline void push_buf(lua_State* L, LuaBuf b) {
    ::new (lua_newuserdatauv(L, sizeof(LuaBuf), 0)) LuaBuf(std::move(b));
    luaL_setmetatable(L, LuaBuf::kName);
}
inline void push_buf(lua_State* L, NumType t, std::string bytes) { push_buf(L, LuaBuf{std::make_shared<NumBuf>(t, std::move(bytes))}); }

// Whether scripts may hold so many bytes more of numbers: they count toward
// script.memory_mb beside Lua's own (what nothing uses is let go of first).
inline bool buf_room(lua_State* L, const ScriptUi& s, u64 more) {
    const auto fits = [&] { return !s.mem_limit || (more <= s.mem_limit && s.mem_used + NumBuf::held() + more <= s.mem_limit); };
    if (fits()) return true;
    lua_gc(L, LUA_GCCOLLECT);
    return fits();
}
// What blit.plot takes, read: the value at i (a buffer, or a table of series),
// and with a buffer its options at `opts` (0: none). False once fail() has
// said why it is none (`what`: whose value it is). (luaapi_buffer.cpp)
bool num_plot_at(lua_State* L, int i, int opts, const char* what, NumPlot* out);
inline int no_room(const char* what, const ScriptUi& s) { return fail("%s: there is no room for it in script.memory_mb (%zu MB)", what, s.mem_limit >> 20); }

}  // namespace script

}  // namespace blit

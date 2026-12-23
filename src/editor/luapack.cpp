// Lua values as bytes (luapack.hpp): a letter for what each is, then the
// value, in this machine's byte order. A table is its keys and values in
// turn, to an 'e'.
#include "luapack.hpp"

#include <cstring>

#include "luabuffer.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 64;

template <class T>
void put(std::string* out, T v) {
    char b[sizeof v];
    std::memcpy(b, &v, sizeof v);
    out->append(b, sizeof v);
}

bool pack(lua_State* L, int i, std::string* out, std::string* why, int depth) {
    i = lua_absindex(L, i);
    switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: return *out += lua_toboolean(L, i) ? 't' : 'f', true;
        case LUA_TNUMBER:
            if (lua_isinteger(L, i)) return *out += 'i', put(out, static_cast<i64>(lua_tointeger(L, i))), true;
            return *out += 'd', put(out, static_cast<double>(lua_tonumber(L, i))), true;
        case LUA_TSTRING: {
            const std::string_view s = script::str_at(L, i);
            *out += 's';
            put(out, static_cast<u64>(s.size()));
            out->append(s);
            return true;
        }
        case LUA_TUSERDATA:
            if (const LuaBuf* b = script::buf_at(L, i)) {
                *out += 'b';
                *out += static_cast<char>(b->of->type());
                put(out, static_cast<u64>(b->bytes()));
                out->append(b->data(), b->bytes());
                return true;
            }
            break;
        case LUA_TTABLE:
            if (depth >= kDeepest || !lua_checkstack(L, 4)) return *why = "a table inside itself, or more than 64 deep", false;
            *out += 'T';
            lua_pushnil(L);
            while (lua_next(L, i)) {
                if (!pack(L, -2, out, why, depth + 1) || !pack(L, -1, out, why, depth + 1)) return lua_pop(L, 2), false;
                lua_pop(L, 1);
            }
            *out += 'e';
            return true;
        default: break;
    }
    *why = std::string("a ") + luaL_typename(L, i);
    return false;
}

struct Reader {
    std::string_view left;
    template <class T>
    bool take(T* v) {
        if (left.size() < sizeof *v) return false;
        std::memcpy(v, left.data(), sizeof *v);
        left.remove_prefix(sizeof *v);
        return true;
    }
    bool take(std::string_view* s) {
        u64 n = 0;
        if (!take(&n) || n > left.size()) return false;
        *s = left.substr(0, static_cast<size_t>(n));
        left.remove_prefix(static_cast<size_t>(n));
        return true;
    }
};

// (Nothing left on the stack where it fails.)
bool unpack(lua_State* L, Reader& r, int depth) {
    char what = 0;
    if (!r.take(&what)) return false;
    switch (what) {
        case 't': case 'f': return lua_pushboolean(L, what == 't'), true;
        case 'i': {
            i64 v = 0;
            return r.take(&v) && (lua_pushinteger(L, static_cast<lua_Integer>(v)), true);
        }
        case 'd': {
            double v = 0;
            return r.take(&v) && (lua_pushnumber(L, v), true);
        }
        case 's': {
            std::string_view s;
            return r.take(&s) && (lua_pushlstring(L, s.data(), s.size()), true);
        }
        case 'b': {
            u8 type = 0;
            std::string_view s;
            if (!r.take(&type) || type > static_cast<u8>(NumType::kU64) || !r.take(&s)) return false;
            script::push_buf(L, static_cast<NumType>(type), std::string(s));
            return true;
        }
        case 'T': {
            if (depth >= kDeepest || !lua_checkstack(L, 4)) return false;
            lua_newtable(L);
            while (!r.left.empty() && r.left.front() != 'e') {
                if (!unpack(L, r, depth + 1)) return lua_pop(L, 1), false;
                const bool key = lua_type(L, -1) != LUA_TNUMBER || lua_tonumber(L, -1) == lua_tonumber(L, -1);  // (not a number: no key of Lua's)
                if (!key || !unpack(L, r, depth + 1)) return lua_pop(L, 2), false;
                lua_rawset(L, -3);
            }
            if (r.left.empty()) return lua_pop(L, 1), false;
            r.left.remove_prefix(1);
            return true;
        }
        default: return false;
    }
}

}  // namespace

bool lua_pack(lua_State* L, int i, std::string* out, std::string* why) { return pack(L, i, out, why, 0); }

bool lua_unpack(lua_State* L, std::string_view bytes) {
    Reader r{bytes};
    if (!unpack(L, r, 0)) return false;
    if (r.left.empty()) return true;
    return lua_pop(L, 1), false;
}

}  // namespace blit

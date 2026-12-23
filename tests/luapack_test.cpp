// Lua values as bytes and back (src/editor/luapack.hpp): each kind comes
// back as it was, what cannot be kept is named, and bytes that are not a
// value (every cut and changed one of a good one) are refused.
#include "luapack.hpp"

#include <cstdio>
#include <string>

#include "luabuffer.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// What a value is, in one line: its keys in order, a whole number's kind apart from a fraction's.
static const char* const kShow = R"lua(
function show(v)
  if type(v) == "string" then return string.format("%q", v) end
  if type(v) ~= "table" then return math.type(v) == "float" and string.format("%a", v) or tostring(v) end
  local out = {}
  for k, x in pairs(v) do out[#out + 1] = "[" .. show(k) .. "]=" .. show(x) end
  table.sort(out)
  return "{" .. table.concat(out, ",") .. "}"
end
)lua";

static std::string run(lua_State* L, const std::string& code) {
    if (luaL_dostring(L, code.c_str()) != LUA_OK) return std::string("error: ") + lua_tostring(L, -1);
    return {};
}
static std::string show(lua_State* L) {  // (the value on top, popped)
    lua_getglobal(L, "show");
    lua_insert(L, -2);
    lua_call(L, 1, 1);
    const std::string out(script::str_at(L, -1));
    lua_pop(L, 1);
    return out;
}

int main() {
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    static const luaL_Reg kGc[] = {{"__gc", [](lua_State* S) { return static_cast<LuaBuf*>(lua_touserdata(S, 1))->of.reset(), 0; }}, {nullptr, nullptr}};
    luaL_newmetatable(L, LuaBuf::kName);
    luaL_setfuncs(L, kGc, 0);
    lua_settop(L, 0);
    check("the test's own Lua", run(L, kShow), "");

    std::string good;
    for (const char* v : {"true", "false", "1", "1.0", "-9223372036854775807", "0.1", "1/0", "\"\"", "\"a\\0b\\xff\"", "{}", "{1, 2, 3}", "{1, nil, 3, x = {y = {false}}, [1.5] = \"half\", [true] = 0, [\"\"] = 1}"}) {
        check(v, run(L, std::string("return ") + v), "");
        lua_pushvalue(L, -1);
        const std::string want = show(L);
        std::string bytes, why;
        const bool ok = lua_pack(L, -1, &bytes, &why);
        lua_pop(L, 1);
        check(v, ok && lua_unpack(L, bytes) ? show(L) : "refused: " + why, want);
        good = bytes;
    }
    // Every cut of the last: none is a value; every changed byte: no crash, and nothing left on the stack.
    int taken = 0;
    for (size_t n = 0; n < good.size(); ++n) taken += lua_unpack(L, std::string_view(good).substr(0, n));
    check("cut short: refused", std::to_string(taken), "0");
    for (size_t n = 0; n < good.size(); ++n)
        for (const int c : std::initializer_list<int>{0, 'T', 'e', 's', 'b', 'd', 255}) {
            std::string bad = good;
            bad[n] = static_cast<char>(c);
            if (lua_unpack(L, bad)) lua_pop(L, 1);
        }
    check("the stack as it was", std::to_string(lua_gettop(L)), "0");
    check("more after it: refused", lua_unpack(L, "tt") ? "taken" : "refused", "refused");

    for (const auto& [code, want] : {std::pair{"return print", "a function"}, {"return {1, {coroutine.create(print)}}", "a thread"}, {"local t = {} t.t = t return t", "a table inside itself, or more than 64 deep"}, {"return io.stdout", "a userdata"}}) {
        check(code, run(L, code), "");
        std::string bytes, why;
        check(code, lua_pack(L, -1, &bytes, &why) ? "kept" : why, want);
        check("the stack under it", std::to_string(lua_gettop(L)), "1");
        lua_settop(L, 0);
    }

    // A slice of a buffer: its own numbers and type.
    auto of = std::make_shared<NumBuf>(NumType::kI16, 5);
    for (size_t i = 0; i < 5; ++i) num_put(of->write(), NumType::kI16, i, static_cast<i64>(i * 10));
    script::push_buf(L, LuaBuf{of, 1, 3, false});
    std::string bytes, why;
    const bool ok = lua_pack(L, -1, &bytes, &why) && lua_unpack(L, bytes);
    const LuaBuf* b = ok ? script::buf_at(L, -1) : nullptr;
    check("a buffer", b ? std::string(num_name(b->of->type())) + " " + std::to_string(b->size()) + " " + num_text(b->data(), NumType::kI16, 2) : why, "i16 3 30");
    lua_close(L);
    std::printf(failed ? "%d failed\n" : "luapack: all passed\n", failed);
    return failed ? 1 : 0;
}

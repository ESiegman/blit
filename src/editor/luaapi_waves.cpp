// blit.waves: a wave tab's signals said by a function of a script's
// ("Waves: translate with a script…"; appwavescript.cpp calls it).
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include <cstdlib>

#include "json.hpp"
#include "wavescript.hpp"

namespace blit {

namespace {
struct WavesLua;
}  // namespace

template <>
struct ScriptApi::Area<WavesLua> : ScriptApi {
    // blit.waves.translator(name, fn, [opts]): fn(value, signal) says what is
    // shown for a value: text, a number (a row of numbers can be a plot), or
    // nil for nothing. fn false takes the translator away.
    static int translator(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty() || (!lua_isfunction(L, 2) && lua_toboolean(L, 2))) return fail("blit.waves.translator: a name and a function are wanted");
        if (str_at(L, 1).find_first_of(" \t=:/.\"") != std::string_view::npos) return fail("blit.waves.translator: its name is one word, with no : / . or = in it");
        App::ScriptUi& s = ui(L);
        ScriptUi::WaveTranslator t;
        t.name = std::string(str_at(L, 1));
        t.owner = owner(L);
        t.id = s.next_wave_translator++;
        if (lua_istable(L, 3)) t.takes_x = field(L, 3, "x") != LUA_TNIL && lua_toboolean(L, -1), lua_pop(L, 1);
        std::erase_if(s.wave_translators, [&](ScriptUi::WaveTranslator& had) {
            if (had.name != t.name) return false;
            s.unref(had.fn);
            return true;
        });
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            t.fn = luaL_ref(L, LUA_REGISTRYINDEX);
            s.wave_translators.push_back(std::move(t));
        }
        post_wake(Wake::kWave);  // (rows of its on show: asked again)
        return 0;
    }

    // blit.waves.translators() -> their names
    static int translators(lua_State* L) {
        lua_newtable(L);
        lua_Integer i = 0;
        for (const ScriptUi::WaveTranslator& t : ui(L).wave_translators) {
            lua_pushlstring(L, t.name.data(), t.name.size());
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<WavesLua>;
const luaL_Reg kWaves[] = {{"translator", api<Api::translator>}, {"translators", api<Api::translators>}, {nullptr, nullptr}};

// A word of a key (wavescript.hpp) as Lua has it: bits an integer (as text, "0x...", past 64 of them; "10xz" with an x or a z in them).
void push_word(lua_State* L, std::string_view w) {
    if (w.empty() || w == "-") return void(lua_pushboolean(L, 0));
    if (w[0] == '0' && w.size() <= 18) return void(lua_pushinteger(L, static_cast<lua_Integer>(std::strtoull(std::string(w).c_str(), nullptr, 16))));
    if (w[0] == 'r') return void(lua_pushnumber(L, std::strtod(std::string(w.substr(1)).c_str(), nullptr)));
    if (w[0] == '"') {
        json::Doc d;
        const std::string text = d.parse(std::string(w)) ? std::string(d.root().str()) : std::string();
        return void(lua_pushlstring(L, text.data(), text.size()));
    }
    if (w[0] == 'b') w.remove_prefix(1);
    lua_pushlstring(L, w.data(), w.size());
}

const LuaDocs kWavesDocs{
    "What a wave tab shows of a signal's values ([A wave tab's translators](plugins.md#a-wave-tabs-translators)).",
    {
        {"translator", "fun(name: string, fn: (fun(value: any, signal: { name: string, width: integer }): string|number|nil)|false, opts?: { x?: boolean })",
         "Adds a way to show values, chosen for a row in the wave tab; `false` takes it away. With `x` it is called for values that are not known too."},
        {"translators", "fun(): string[]",
         "The names of the translators given."},
    }};
}  // namespace

BLIT_LUA(waves, 3500, kWaves, kWavesDocs)

namespace script {

// A key's value pushed: one signal's alone, several's as a list. (With an x
// or a z in it: false, which _run passes over, unless the function takes them.)
void push_wave_key(lua_State* L, std::string_view key, bool takes_x) {
    if (!takes_x && wave_key_unknown(key)) return void(lua_pushboolean(L, 0));
    if (key.find('\t') == std::string_view::npos) return push_word(L, key);
    lua_newtable(L);
    lua_Integer n = 0;
    for (size_t at = 0; at <= key.size();) {
        const size_t e = std::min(key.find('\t', at), key.size());
        push_word(L, key.substr(at, e - at));
        lua_rawseti(L, -2, ++n);
        at = e + 1;
    }
}

// (Run with the table `blit`, its lines left out: open_table, luaapi.cpp.)
extern const char* const kWavesLua = R"lua(
local blit = ...
local pcall, type, tostring = pcall, type, tostring

-- n values said by fn: text, a number, nothing, or a table with the error.
function blit.waves._run(fn, values, n, signals)
  local out, about = {}, #signals == 1 and signals[1] or signals
  for i = 1, n do
    if values[i] ~= false then
      local ok, said = pcall(fn, values[i], about)
      if not ok then said = { tostring(said) }
      elseif said ~= nil and type(said) ~= "string" and type(said) ~= "number" then said = tostring(said) end
      out[i] = said
    end
  end
  return out
end
)lua";

}  // namespace script

}  // namespace blit

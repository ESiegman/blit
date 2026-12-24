// blit.serial and blit.vivado: a serial port's decoders, and Vivado's
// messages explained.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "vivadomsgs.hpp"

namespace blit {

namespace {
struct EmbeddedLua;
}  // namespace

template <>
struct ScriptApi::Area<EmbeddedLua> : ScriptApi {
    // blit.vivado.explain(id, says, why): a Vivado message explained (vivadomsgs.hpp), or one of blit's said another way.
    static int vivado_explain(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2) || !is_str(L, 3)) return fail("blit.vivado.explain: an ID (\"Synth 8-327\"), what the message says, and what it means are wanted");
        vivado_message_add(std::string(str_at(L, 1)), std::string(str_at(L, 2)), std::string(str_at(L, 3)));
        return 0;
    }

    // blit.vivado.messages() -> {id = {says =, why =}} for every message explained.
    static int vivado_list(lua_State* L) {
        lua_newtable(L);
        for (const VivadoMessage& m : vivado_messages()) {
            lua_newtable(L);
            lua_pushstring(L, m.says);
            lua_setfield(L, -2, "says");
            lua_pushstring(L, m.why);
            lua_setfield(L, -2, "why");
            lua_setfield(L, -2, m.id);
        }
        return 1;
    }

    // blit.serial.decoder(name, fn): a decoder of a serial port's bytes,
    // chosen with "Decode the port's frames...": fn(bytes) is given what has
    // come and not been used yet, and gives back its frames (a list: each a
    // string, or a table of named values) and how many bytes it used.
    static int serial_decoder(lua_State* L) {
        if (!is_str(L, 1) || !lua_isfunction(L, 2)) return fail("blit.serial.decoder: a name and a function are wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        lua_pushvalue(L, 2);
        const int fn = luaL_ref(L, LUA_REGISTRYINDEX);
        for (ScriptUi::SerialDecoder& d : s.serial_decoders)
            if (d.name == name) {
                s.unref(d.fn);
                d.fn = fn, d.owner = owner(L);
                return 0;
            }
        s.serial_decoders.push_back({name, fn, owner(L)});
        return 0;
    }

    // blit.serial.decoders(): their names.
    static int serial_decoders(lua_State* L) {
        lua_newtable(L);
        lua_Integer i = 0;
        for (const ScriptUi::SerialDecoder& d : ui(L).serial_decoders) {
            lua_pushlstring(L, d.name.data(), d.name.size());
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<EmbeddedLua>;
const luaL_Reg kSerial[] = {{"decoder", api<Api::serial_decoder>}, {"decoders", api<Api::serial_decoders>}, {nullptr, nullptr}};
const luaL_Reg kVivado[] = {{"explain", api<Api::vivado_explain>}, {"messages", api<Api::vivado_list>}, {nullptr, nullptr}};

const LuaDocs kSerialDocs{
    "Decoders of a serial port's bytes ([The serial monitor](embedded.md#the-serial-monitor)).",
    {
        {"decoder", "fun(name: string, fn: (fun(bytes: string): (string|table)[], integer))",
         R"lua(Adds a decoder, chosen with "Decode the port's frames…": given the bytes not used yet, it gives its frames (each a text, or a table of named values) and how many bytes it used.)lua"},
        {"decoders", "fun(): string[]",
         "The names of the decoders given."},
    }};
const LuaDocs kVivadoDocs{
    "Vivado's messages in other words ([FPGA build results](fpga.md#fpga-build-results)).",
    {
        {"explain", "fun(id: string, says: string, why: string)",
         R"lua(Explains a message by its ID (`"Synth 8-327"`): what it says, and what it means.)lua"},
        {"messages", "fun(): table<string, { says: string, why: string }>",
         "Every message explained, by its ID."},
    }};
}  // namespace

BLIT_LUA(serial, 1900, kSerial, kSerialDocs)
BLIT_LUA(vivado, 2100, kVivado, kVivadoDocs)

}  // namespace blit

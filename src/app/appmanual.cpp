// What blit has, as the manual's reference pages list it (Debug builds
// only): `blit --clean --reference` prints JSON of every command with its
// keys on a Mac and elsewhere, the command menu, every setting, and every
// function of the Lua API, and docs/generate.py writes the pages from it.
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "appcommands.hpp"
#include "appleader.hpp"
#include "json.hpp"
#include "luaapi.hpp"
#include "settingdocs.hpp"

namespace blit {

namespace {

// A chord in words, on a Mac or elsewhere (chord_text's are this system's).
std::string chord_words(const Chord& c, bool mac) {
    std::string s;
    if (c.mods & kP) s += mac ? "Cmd+" : "Ctrl+";
    if (c.mods & kC) s += "Ctrl+";
    if (c.mods & kA) s += mac ? "Option+" : "Alt+";
    if (c.mods & kS) s += "Shift+";
    std::string name = SDL_GetKeyName(c.key);
    if (name == "Return") name = "Enter";
    else if (name == "Escape") name = "Esc";
    return s + name;
}

void put(std::string& out, const char* key, std::string_view value) {
    if (out.back() != '{') out += ',';
    json::quote(out, key);
    out += ':';
    json::quote(out, value);
}

// The names in the table on the stack's top that a script may use, each
// with whether it is a function ("name()").
void names_in(lua_State* L, std::string& out) {
    out += '[';
    lua_pushnil(L);
    while (lua_next(L, -2)) {
        if (lua_type(L, -2) == LUA_TSTRING && lua_tostring(L, -2)[0] != '_') {
            if (out.back() != '[') out += ',';
            json::quote(out, std::string(lua_tostring(L, -2)) + (lua_isfunction(L, -1) ? "()" : ""));
        }
        lua_pop(L, 1);
    }
    out += ']';
}

void docs_of(const LuaDocs& docs, std::string& out) {
    put(out, "about", docs.about);
    put(out, "types", docs.types);
    out += ",\"list\":[";
    for (const LuaDoc& d : docs.list) {
        if (out.back() != '[') out += ',';
        out += '{';
        put(out, "name", d.name);
        put(out, "type", d.type);
        put(out, "about", d.about);
        out += '}';
    }
    out += ']';
}

}  // namespace

std::string App::reference() {
    std::string out = "{";
    // The commands, as each system has them: the areas' blocks run twice,
    // into lists of their own.
    std::vector<Commands::Area> areas = Commands::areas();
    std::ranges::sort(areas, [](const Commands::Area& x, const Commands::Area& y) { return x.order != y.order ? x.order < y.order : std::string_view(x.name) < y.name; });
    const bool here = g_mac_keys;
    for (const bool mac : {true, false}) {
        g_mac_keys = mac;
        Commands list;
        CommandReg reg{*this, list};
        for (const Commands::Area& area : areas) area.add(*this, reg);
        out += mac ? "\"mac\":[" : ",\"other\":[";
        for (const Commands::Command& c : list.all) {
            if (c.dev) continue;
            if (out.back() != '[') out += ',';
            out += '{';
            put(out, "title", c.title);
            std::string keys;
            for (const Chord& ch : c.keys) keys += (keys.empty() ? "" : "\n") + chord_words(ch, mac);
            put(out, "keys", keys);
            out += '}';
        }
        out += ']';
    }
    g_mac_keys = here;
    out += ",\"menu\":[";
    for (const LeaderFeature::CommandLeaf& l : LeaderFeature::command_tree()) {
        if (out.back() != '[') out += ',';
        out += '{';
        put(out, "keys", l.keys);
        put(out, "label", l.label);
        put(out, "command", l.command);
        out += '}';
    }
    out += "],\"settings\":[";
    for (const char* k : config_keys()) {
        if (out.back() != '[') out += ',';
        out += '{';
        put(out, "key", k);
        put(out, "about", setting_about(k));
        out += '}';
    }
    out += ']';
    put(out, "template", settings_template());
    // The Lua API: what is said of it, and what the table `blit` has.
    if (!script_ensure()) return out + "}\n";
    lua_State* L = script_->L;
    lua_getglobal(L, "blit");
    out += ",\"lua\":[{\"name\":\"\"";
    docs_of(lua_top_docs(), out);
    out += ",\"there\":";
    names_in(L, out);
    out += '}';
    for (const LuaTable& t : LuaTable::sorted()) {
        out += ",{\"name\":";
        json::quote(out, t.name);
        docs_of(*t.docs, out);
        out += ",\"there\":";
        lua_getfield(L, -1, t.name);
        names_in(L, out);
        lua_pop(L, 1);
        out += '}';
    }
    lua_pop(L, 1);
    return out + "]}\n";
}

}  // namespace blit

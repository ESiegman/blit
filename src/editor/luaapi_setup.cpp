// blit.setup: the setups (scriptsetup.hpp) as scripts see them, and whose a
// function is: what a setup gives blit is marked its own, so that what it
// registers when it is called is the setup's too. The tables a setup's file
// changes (its globals, the modules it required, blit's own) are put back
// by _before, _after and _undo, which src/app/appsetups.cpp calls round it.
#include "luaapi.hpp"

namespace blit {

void ScriptApi::setup_marks(lua_State* L, const std::string& who) {
    App::ScriptUi& s = ui(L);
    if (!lua_checkstack(L, 12)) return;
    const int top = lua_gettop(L);
    if (s.setup_fns == LUA_NOREF) {
        lua_newtable(L);
        lua_createtable(L, 0, 1);
        lua_pushliteral(L, "k");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
        s.setup_fns = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, s.setup_fns);
    const int marks = top + 1;
    int left = 1000;  // (values looked at: a table of options is small)
    auto mark = [&](auto&& self, int i, int depth) -> void {
        if (lua_iscfunction(L, i)) return;
        if (lua_isfunction(L, i)) {
            lua_pushvalue(L, i);
            lua_pushlstring(L, who.data(), who.size());
            lua_rawset(L, marks);
        } else if (lua_istable(L, i) && depth < 3 && lua_checkstack(L, 6)) {
            i = lua_absindex(L, i);
            const int had = lua_gettop(L);
            for (lua_pushnil(L); left-- > 0 && lua_next(L, i); lua_pop(L, 1)) self(self, lua_gettop(L), depth + 1);
            lua_settop(L, had);
        }
    };
    for (int i = 1; i <= top; ++i) mark(mark, i, 0);
    lua_settop(L, top);
}

std::string ScriptApi::setup_of_fn(lua_State* L, int i) {
    App::ScriptUi& s = ui(L);
    if (!lua_isfunction(L, i) || (s.setup_fns == LUA_NOREF && s.setups.empty())) return {};
    i = lua_absindex(L, i);
    if (s.setup_fns != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, s.setup_fns);
        lua_pushvalue(L, i);
        const std::string who = lua_rawget(L, -2) == LUA_TSTRING ? std::string(str_at(L, -1)) : std::string();
        lua_pop(L, 2);
        if (!who.empty()) return who;
    }
    lua_Debug at;
    lua_pushvalue(L, i);
    if (!lua_getinfo(L, ">S", &at) || !at.source) return {};
    if (s.session() && std::string_view(at.source) == "=(:lua)") return ScriptUi::kSession;
    return s.owner_of_source(at.source).empty() ? s.setup_of_source(at.source) : std::string();
}

namespace {
struct SetupLua;
}  // namespace

template <>
struct ScriptApi::Area<SetupLua> : ScriptApi {
    static constexpr const char* kKinds[] = {"machine", "host", "project", "private", "session"};

    // blit.setup.list() -> {{name =, kind =, path =, keys =, commands =, handlers =, settings =}, ...}, the lowest first
    static int list(lua_State* L) {
        const App::ScriptUi& s = ui(L);
        lua_createtable(L, static_cast<int>(s.setups.size()), 0);
        lua_Integer n = 0;
        for (const ScriptUi::Setup& x : s.setups) {
            lua_createtable(L, 0, 7);
            lua_pushlstring(L, x.name.data(), x.name.size());
            lua_setfield(L, -2, "name");
            lua_pushstring(L, kKinds[x.kind]);
            lua_setfield(L, -2, "kind");
            if (!x.path.empty()) lua_pushlstring(L, x.path.data(), x.path.size()), lua_setfield(L, -2, "path");
            const auto its = [&](const auto& list) { return static_cast<lua_Integer>(std::ranges::count_if(list, [&](const auto& it) { return it.owner == x.name; })); };
            lua_pushinteger(L, its(s.maps.all()));
            lua_setfield(L, -2, "keys");
            lua_pushinteger(L, its(s.commands));
            lua_setfield(L, -2, "commands");
            lua_pushinteger(L, its(s.handlers));
            lua_setfield(L, -2, "handlers");
            lua_pushinteger(L, static_cast<lua_Integer>(x.settings.size()));
            lua_setfield(L, -2, "settings");
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }

    // blit.setup.on_leave(fn): called before what the caller's setup made goes
    static int on_leave(lua_State* L) {
        if (!lua_isfunction(L, 1)) return fail("blit.setup.on_leave: a function is wanted");
        ScriptUi::Setup* x = ui(L).setup(owner(L));
        if (!x) return fail("blit.setup.on_leave: this is called from no project's, machine's or temporary setup (a plugin has blit.plugin.on_unload)");
        lua_pushvalue(L, 1);
        x->on_leave.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
        return 0;
    }
};

namespace {
using Api = ScriptApi::Area<SetupLua>;
const luaL_Reg kSetup[] = {{"list", api<Api::list>}, {"on_leave", api<Api::on_leave>}, {nullptr, nullptr}};

const LuaDocs kSetupDocs{
    "What the files of a project, of a machine and a temporary session set up, each taken out whole ([Setups](plugins.md#setups)).",
    {
        {"list", "fun(): { name: string, kind: \"machine\"|\"host\"|\"project\"|\"private\"|\"session\", path?: string, keys: integer, commands: integer, handlers: integer, settings: integer }[]",
         "The setups in effect, the lowest first, and how much each has made."},
        {"on_leave", "fun(fn: fun())",
         "Calls a function before the calling setup is taken out, as its project is left or its file is run again."},
    }};
}  // namespace

BLIT_LUA(setup, 3050, kSetup, kSetupDocs)

namespace script {

extern const char* const kSetupLua = R"lua(
local S = (...).setup
local blit, next, rawget, rawset, rawequal, type = ..., next, rawget, rawset, rawequal, type
local most = 5000  -- (a bigger table is data: not looked at)

-- The tables a file may change, as they are: Lua's globals and the tables
-- among them, the modules, blit's own.
function S._before()
  local was = {}
  local function take(t, deep)
    if was[t] ~= nil then return end
    local copy, n = {}, 0
    was[t] = copy
    for k, v in next, t do
      n = n + 1
      if n > most then was[t] = false return end
      copy[k] = v
    end
    if deep > 0 then
      for _, v in next, copy do
        if type(v) == "table" then take(v, deep - 1) end
      end
    end
  end
  take(blit, 3)
  take(package, 1)
  take(_G, 1)
  return was
end

-- What is another now: each {table, key, what it was, what it is}.
function S._after(was)
  local out = {}
  for t, copy in next, was do
    if copy then
      for k, v in next, t do
        if not rawequal(copy[k], v) then out[#out + 1] = { t, k, copy[k], v } end
      end
      for k, v in next, copy do
        if rawget(t, k) == nil then out[#out + 1] = { t, k, v, nil } end
      end
    end
  end
  return out
end

-- Put back, but for what has been changed again since.
function S._undo(list)
  for i = #list, 1, -1 do
    local c = list[i]
    if rawequal(rawget(c[1], c[2]), c[4]) then rawset(c[1], c[2], c[3]) end
  end
end
)lua";

}  // namespace script

}  // namespace blit

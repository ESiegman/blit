// blit.share: sharing the editor with others, as a script starts, joins and
// follows it.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appshare.hpp"

namespace blit {

namespace {
struct ShareLua;
}  // namespace

template <>
struct ScriptApi::Area<ShareLua> : ScriptApi {
    // Live sharing (appshare.cpp): blit.share.start([{port=, lan=, unix=, ssh=}])
    // -> the join string ("" while an ssh host is still to listen), or nil;
    // blit.share.join(join) -> true or false; blit.share.stop();
    // blit.share.follow([name]); blit.share.state() -> {role, join, host, peers, files}.
    static int share_start(lua_State* L) {
        App& a = app(L);
        ShareHow how;
        if (lua_istable(L, 1)) {
            lua_getfield(L, 1, "port");
            if (lua_isinteger(L, -1) && lua_tointeger(L, -1) > 0 && lua_tointeger(L, -1) < 65536) how.port = static_cast<u16>(lua_tointeger(L, -1));
            lua_getfield(L, 1, "lan");
            how.lan = lua_toboolean(L, -1);
            lua_getfield(L, 1, "unix");
            how.unix_socket = lua_toboolean(L, -1);
            lua_getfield(L, 1, "ssh");
            if (is_str(L, -1)) how.ssh = std::string(str_at(L, -1));
            lua_pop(L, 4);
        }
        if (!a.sharing().start(how)) {
            lua_pushnil(L);
            return 1;
        }
        const std::string j = a.sharing().join_string();
        lua_pushlstring(L, j.data(), j.size());
        return 1;
    }

    static int share_join(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.share.join: a join string is wanted");
        lua_pushboolean(L, app(L).sharing().join(std::string(str_at(L, 1))));
        return 1;
    }

    static int share_stop(lua_State* L) {
        app(L).sharing().stop();
        return 0;
    }

    static int share_follow(lua_State* L) {
        app(L).sharing().follow(is_str(L, 1) ? std::string(str_at(L, 1)) : std::string());
        return 0;
    }

    static int share_state(lua_State* L) {
        std::string role, join, host;
        std::vector<std::string> peers, files;
        app(L).sharing().state(&role, &join, &host, &peers, &files);
        lua_newtable(L);
        lua_pushlstring(L, role.data(), role.size());
        lua_setfield(L, -2, "role");
        lua_pushlstring(L, join.data(), join.size());
        lua_setfield(L, -2, "join");
        lua_pushlstring(L, host.data(), host.size());
        lua_setfield(L, -2, "host");
        for (const auto& [key, list] : {std::pair{"peers", &peers}, std::pair{"files", &files}}) {
            lua_newtable(L);
            for (size_t i = 0; i < list->size(); ++i) {
                lua_pushlstring(L, (*list)[i].data(), (*list)[i].size());
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            lua_setfield(L, -2, key);
        }
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<ShareLua>;
const luaL_Reg kShare[] = {{"start", api<Api::share_start>}, {"join", api<Api::share_join>}, {"stop", api<Api::share_stop>},
                           {"follow", api<Api::share_follow>}, {"state", api<Api::share_state>}, {nullptr, nullptr}};

const LuaDocs kShareDocs{
    "A session shared with others ([Sharing a session](remote.md#sharing-a-session)).",
    {
        {"start", "fun(opts?: { port?: integer, lan?: boolean, unix?: string|boolean, ssh?: string }): string?",
         R"lua(Shares this session and gives the text to join it with: `""` while an ssh host is still to listen, nil when it could not.)lua"},
        {"join", "fun(join: string): boolean",
         "Joins a shared session."},
        {"stop", "fun()",
         "Ends the sharing, or leaves the session."},
        {"follow", "fun(name?: string)",
         "Follows someone's cursor; no name follows nobody."},
        {"state", R"lua(fun(): { role: "host"|"guest"|"none", join: string, host: string, peers: string[], files: string[] })lua",
         "Whether a session is shared, by whom, who is in it, and the files it has."},
    }};
}  // namespace

BLIT_LUA(share, 2300, kShare, kShareDocs)

}  // namespace blit

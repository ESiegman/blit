// blit.git: the repository's status and branches, as a script reads them.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appgit.hpp"
#include "git.hpp"

namespace blit {

namespace {
struct GitLua;
}  // namespace

template <>
struct ScriptApi::Area<GitLua> : ScriptApi {
    // blit.git.status() -> {root =, branch =, head =, upstream =, ahead =, behind =, origin =,
    //   merging =, rebasing =, files = {{path =, index =, work =, staged =, conflict =}, ...}}
    // or nil (not in a repository, or git off). What the Git tab knows: the GitStatus event
    // says when it changes.
    static int git_status(lua_State* L) {
        const GitStatus* st = app(L).git().status_known();
        if (!st || !st->repo) return lua_pushnil(L), 1;
        lua_createtable(L, 0, 12);
        auto text = [&](const char* k, const std::string& v) {
            lua_pushlstring(L, v.data(), v.size());
            lua_setfield(L, -2, k);
        };
        text("root", st->root);
        text("branch", st->branch);
        text("head", st->head);
        text("upstream", st->upstream);
        text("origin", st->origin);
        lua_pushinteger(L, st->ahead);
        lua_setfield(L, -2, "ahead");
        lua_pushinteger(L, st->behind);
        lua_setfield(L, -2, "behind");
        lua_pushboolean(L, st->merging);
        lua_setfield(L, -2, "merging");
        lua_pushboolean(L, st->rebasing);
        lua_setfield(L, -2, "rebasing");
        lua_createtable(L, static_cast<int>(std::min<size_t>(st->entries.size(), 1u << 16)), 0);
        lua_Integer k = 0;
        for (const GitEntry& e : st->entries) {
            lua_createtable(L, 0, 5);
            text("path", e.path);
            const char ix[2] = {e.index, 0}, wk[2] = {e.work, 0};
            lua_pushstring(L, ix);
            lua_setfield(L, -2, "index");
            lua_pushstring(L, wk);
            lua_setfield(L, -2, "work");
            lua_pushboolean(L, e.staged());
            lua_setfield(L, -2, "staged");
            lua_pushboolean(L, e.conflict);
            lua_setfield(L, -2, "conflict");
            lua_rawseti(L, -2, ++k);
        }
        lua_setfield(L, -2, "files");
        return 1;
    }

    // blit.git.branches() -> {{name =, current =, remote =}, ...} (nil: no repository)
    static int git_branches(lua_State* L) {
        const std::vector<GitBranch>* bs = app(L).git().branches_known();
        if (!bs) return lua_pushnil(L), 1;
        lua_createtable(L, static_cast<int>(std::min<size_t>(bs->size(), 1u << 16)), 0);
        lua_Integer k = 0;
        for (const GitBranch& b : *bs) {
            lua_createtable(L, 0, 3);
            lua_pushlstring(L, b.name.data(), b.name.size());
            lua_setfield(L, -2, "name");
            lua_pushboolean(L, b.current);
            lua_setfield(L, -2, "current");
            lua_pushboolean(L, b.remote);
            lua_setfield(L, -2, "remote");
            lua_rawseti(L, -2, ++k);
        }
        return 1;
    }

    // blit.git.on(fn): fn({branch =, root =}) whenever git's status is read again (the GitStatus event's handler); its id, for blit.off.
    static int git_on(lua_State* L) {
        if (!lua_isfunction(L, 1)) return fail("blit.git.on: a function is wanted");
        lua_settop(L, 1);
        lua_pushstring(L, "GitStatus");
        lua_insert(L, 1);
        return on_events(L);
    }
};

namespace {
using Api = ScriptApi::Area<GitLua>;
const luaL_Reg kGit[] = {{"status", api<Api::git_status>}, {"branches", api<Api::git_branches>}, {"on", api<Api::git_on>}, {nullptr, nullptr}};

const LuaDocs kGitDocs{
    "What the Git tab knows.",
    {
        {"status", "fun(): { root: string, branch: string, head: string, upstream: string, ahead: integer, behind: integer, origin: string, merging: boolean, rebasing: boolean, files: { path: string, index: string, work: string, staged: boolean, conflict: boolean }[] }?",
         "The repository as git's status last said, or nil outside one. `index` and `work` are git's letters: `M`, `A`, `D`, `?`, `.`."},
        {"branches", "fun(): { name: string, current: boolean, remote: boolean }[]?",
         "The repository's branches, or nil outside one."},
        {"on", "fun(fn: fun(e: blit.Event)): integer",
         "Calls a function whenever git's status is read again. Its number is for `blit.off`."},
    }};
}  // namespace

BLIT_LUA(git, 2400, kGit, kGitDocs)

}  // namespace blit

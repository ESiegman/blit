// blit.fs and blit.secret: files, as a script reads and writes them (on
// another machine too), and secrets kept in the system's keychain.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "secret.hpp"

namespace blit {

namespace {
struct FsLua;
}  // namespace

template <>
struct ScriptApi::Area<FsLua> : ScriptApi {
    // How long another machine is waited for: as long as the script that asks
    // may still run, as this holds up typing (0 for a path here is no matter).
    static u64 until(lua_State* L) {
        const u64 deadline = ui(L).deadline;
        return deadline ? deadline : now_ns() + static_cast<u64>(std::max(100.0f, app(L).cfg_.script_timeout_ms)) * 1'000'000;
    }
    // Why a write there failed: one whose answer did not come in time may be made yet.
    static std::string late(const std::string& path, std::string why, u64 until_ns) {
        return is_remote(path) && now_ns() >= until_ns ? "no answer from the other machine in time (it may be done yet)" : why;
    }

    static int fs_list(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.list: a folder is wanted");
        const std::string path(str_at(L, 1));
        std::string why;
        const RemoteUntil held(until(L));
        const std::vector<FsEntry> all = blit::fs_list(path, FsLinks::kWorking, &why);
        if (!why.empty()) {
            lua_pushnil(L);
            lua_pushstring(L, ("cannot read " + path + ": " + why).c_str());
            return 2;
        }
        lua_createtable(L, static_cast<int>(all.size()), 0);
        for (size_t i = 0; i < all.size(); ++i) {
            lua_createtable(L, 0, 2);
            lua_pushlstring(L, all[i].name.data(), all[i].name.size());
            lua_setfield(L, -2, "name");
            lua_pushstring(L, all[i].dir ? "dir" : "file");
            lua_setfield(L, -2, "type");
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    // blit.secret.get(key) -> the secret, or nil (and why, where it could
    // not be asked); blit.secret.set(key, value) and blit.secret.delete(key)
    // -> true, or nil and why. Kept by the system (secret.hpp): the
    // keychain on macOS, the Secret Service elsewhere, under "blit".
    // The key a script's secret is kept under: a plugin's own ("plugin:NAME:
    // key"), a project's .blit/init.lua's own ("project:FOLDER:key"), with the files it loads, so
    // that neither reads another's nor blit's (its saved ssh passwords); the
    // user's own init.lua's as it is, but not one of blit's own keys.
    static bool secret_key(lua_State* L, std::string* key) {
        const std::string who = plugin_of(L);
        if (!who.empty()) return *key = "plugin:" + who + ":" + *key, true;
        if (const std::string project = project_of(L); !project.empty()) return *key = "project:" + project + ":" + *key, true;
        for (const char* own : {"ssh ", "askpass ", "plugin:", "project:"})
            if (key->starts_with(own)) return false;
        return true;
    }

    static int secret_get(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.secret.get: a key is wanted");
        std::string key(str_at(L, 1)), value, why;
        if (!secret_key(L, &key)) return fail("blit.secret.get: that key is blit's own");
        if (!::blit::secret_get_soon(key, &value, &why)) {
            lua_pushnil(L);
            if (why.empty()) return 1;
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushlstring(L, value.data(), value.size());
        return 1;
    }

    static int secret_set(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.secret.set: a key and its secret are wanted");
        std::string key(str_at(L, 1)), why;
        if (!secret_key(L, &key)) return fail("blit.secret.set: that key is blit's own");
        if (!::blit::secret_set_soon(key, std::string(str_at(L, 2)), &why)) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    static int secret_delete(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.secret.delete: a key is wanted");
        std::string key(str_at(L, 1)), why;
        if (!secret_key(L, &key)) return fail("blit.secret.delete: that key is blit's own");
        if (!::blit::secret_delete_soon(key, &why)) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    // blit.fs.read(path [, most]) -> text, or nil and why; blit.fs.write(path, text) and
    // blit.fs.mkdir(path) -> true, or nil and why. (Another machine's paths too: ssh://host/...)
    static int fs_read(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.read: a path is wanted");
        constexpr i64 kMost = 16 << 20;
        const bool all = lua_isnoneornil(L, 2);  // (the whole file is wanted: a part of it, written back, would lose the rest)
        i64 limit = kMost;
        if (!opt_int(L, 2, limit, &limit)) return fail("blit.fs.read: the most to read is a whole number");
        const u64 most = static_cast<u64>(std::max<i64>(1, limit));
        const std::string path(str_at(L, 1));
        std::string text, why;
        if (is_remote(path)) {
            const RemoteUntil held(until(L));
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(path, &there);
            switch (r ? r->fetch(there, 0, most + 1, most + 1, &text) : -1) {
                case 0: break;
                case 1: why = ": there is no such file"; break;
                case 2: why = ": it is not a file"; break;
                default: why = ": " + remote_error(path); break;
            }
            if (!why.empty()) why = "cannot read " + path + why;
        } else if (!::blit::fs_read(path, &text, most + 1)) {
            why = "cannot read " + path;
        }
        if (why.empty() && text.size() > most) {
            if (all) why = "cannot read " + path + ": it is larger than 16 MB (blit.fs.read(path, most) reads more, or the start of it)";
            else text.resize(most);
        }
        if (!why.empty()) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushlstring(L, text.data(), text.size());
        return 1;
    }

    static int fs_write(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.fs.write: a path and the text are wanted");
        const std::string path(str_at(L, 1));
        if (!hardware_write_ok(L, path)) return fail("blit.fs.write: %s is a device, and hardware is not armed for scripts (Arm hardware for scripts)", path.c_str());
        std::string err;
        const u64 limit = until(L);
        const RemoteUntil held(limit);
        if (!::blit::fs_write(path, str_at(L, 2), &err)) {
            lua_pushnil(L);
            lua_pushstring(L, ("cannot write " + path + ": " + late(path, err, limit)).c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    // blit.fs.edit({[path] = text, ...} or {{path = ..., text = ...}, ...}, what):
    // several files' texts set at once, all or none, as one change to files
    // that "Undo the last change to files" takes back (appfiletx.cpp).
    static int fs_edit(lua_State* L) {
        if (!lua_istable(L, 1)) return fail("blit.fs.edit: a table of paths and their texts is wanted");
        std::vector<std::pair<std::string, std::string>> texts;
        lua_pushnil(L);
        while (lua_next(L, 1) != 0) {
            const size_t had = texts.size();
            if (lua_type(L, -2) == LUA_TSTRING && is_str(L, -1)) {
                texts.emplace_back(std::string(str_at(L, -2)), std::string(str_at(L, -1)));
            } else if (lua_istable(L, -1)) {
                lua_getfield(L, -1, "path");
                lua_getfield(L, -2, "text");
                if (is_str(L, -2) && is_str(L, -1)) texts.emplace_back(std::string(str_at(L, -2)), std::string(str_at(L, -1)));
                lua_pop(L, 2);
            }
            if (texts.size() == had) {  // (none is changed when one is not said)
                if (lua_type(L, -2) == LUA_TSTRING) return fail("blit.fs.edit: the text for %s is not a string", std::string(str_at(L, -2)).c_str());
                return fail("blit.fs.edit: number %lld in the list is not { path = ..., text = ... }, both strings", static_cast<long long>(lua_isinteger(L, -2) ? lua_tointeger(L, -2) : 0));
            }
            lua_pop(L, 1);
        }
        std::string why;
        if (!app(L).files_edit(texts, is_str(L, 2) ? std::string(str_at(L, 2)) : std::string(), &why)) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    static int fs_mkdir(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.mkdir: a path is wanted");
        const std::string path(str_at(L, 1));
        std::string err;
        const u64 limit = until(L);
        const RemoteUntil held(limit);
        if (!fs_mkdirs(path, &err)) {
            lua_pushnil(L);
            lua_pushstring(L, ("cannot make " + path + ": " + late(path, err, limit)).c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    static int fs_exists(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.fs.exists: a path is wanted");
        const RemoteUntil held(until(L));
        std::string why;
        const int kind = fs_kind(std::string(str_at(L, 1)), &why);
        if (kind) lua_pushstring(L, kind == 2 ? "dir" : "file");
        else lua_pushnil(L);
        if (kind || why.empty()) return 1;
        lua_pushstring(L, why.c_str());
        return 2;
    }
};

namespace {
using Api = ScriptApi::Area<FsLua>;
const luaL_Reg kFs[] = {{"list", api<Api::fs_list>},   {"exists", api<Api::fs_exists>}, {"read", api<Api::fs_read>},
                        {"write", api<Api::fs_write>}, {"mkdir", api<Api::fs_mkdir>},   {"edit", api<Api::fs_edit>}, {nullptr, nullptr}};
const luaL_Reg kSecret[] = {{"get", api<Api::secret_get>}, {"set", api<Api::secret_set>}, {"delete", api<Api::secret_delete>}, {nullptr, nullptr}};

const LuaDocs kFsDocs{
    "Files and folders, on this machine or another (`ssh://HOST/path`). Another machine is waited for no longer than the script may run (`blit.opt.script.timeout_ms`).",
    {
        {"list", R"lua(fun(dir: string): { name: string, type: "file"|"dir" }[]?, string?)lua",
         "What is in a folder, by name, or nil and why it cannot be read."},
        {"exists", R"lua(fun(path: string): "file"|"dir"|nil, string?)lua",
         "Whether a path is a file or a folder; nil when there is nothing there, nil and why when that cannot be told."},
        {"read", "fun(path: string, most?: integer): string?, string?",
         "A file's text, or nil and why. With `most`, no more than its first `most` bytes; without, a file over 16 MB is not read."},
        {"write", "fun(path: string, text: string): boolean?, string?",
         "Writes a file, or gives nil and why."},
        {"mkdir", "fun(path: string): boolean?, string?",
         "Makes a folder and those above it, or gives nil and why."},
        {"edit", "fun(files: table<string, string>|{ path: string, text: string }[], what?: string): boolean?, string?",
         R"lua(Sets several files' texts at once, all or none, or gives nil and why. A file that is not there is made, and an open one changes in its tab, in one undo step. "Undo the last change to files" takes it all back; `what` is how it names it.)lua"},
        {"watch", "fun(path: string, opts?: { recursive?: boolean, settle?: integer }, fn?: fun(changes: blit.Change[])): blit.Watch",
         "Watches a file or a folder for changes. See [Watching files and folders](plugins.md#watching-files-and-folders)."},
    },
    R"lua(---@class blit.Change
---@field path string
---@field type "created"|"changed"|"deleted"
---@field dir boolean?

---@class blit.Watch
---@field next fun(self, opts?: { timeout?: integer }): blit.Change[]?, string? In a task, waits for the next changes.
---@field stop fun(self) Watches no more.
)lua"};
const LuaDocs kSecretDocs{
    "Tokens and passwords, kept by the system: the login keychain on a Mac, the Secret Service (`secret-tool`) elsewhere. Each plugin has keys of its own, and a project's `.blit/init.lua`, with the files it loads, its folder's, so none reads another's or blit's. Keys starting `ssh `, `askpass `, `plugin:` or `project:` are refused.",
    {
        {"get", "fun(key: string): string?, string?",
         "A secret, or nil; nil and why when the keychain cannot be asked, or has not answered in three seconds (it may be asking you first: try again then)."},
        {"set", "fun(key: string, value: string): boolean?, string?",
         "Keeps a secret, or gives nil and why; one the keychain has not answered about in three seconds is kept once it has."},
        {"delete", "fun(key: string): boolean?, string?",
         "Forgets a secret, or gives nil and why; the same three seconds hold."},
    }};
}  // namespace

BLIT_LUA(fs, 200, kFs, kFsDocs)
BLIT_LUA(secret, 1800, kSecret, kSecretDocs)

}  // namespace blit

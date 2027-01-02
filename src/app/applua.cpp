// Scripts, in Lua 5.5: init.lua beside the settings file, the modules it
// requires from lua/ there, the files in plugin/ there, and plugins (each a
// folder with lua/ and plugin/ in it) under blit's data folder. What they
// can reach is the table `blit`: settings (blit.opt), keys (blit.map),
// commands (blit.command), events (blit.on), the open files (blit.lines and
// the like), floating boxes, pickers and messages (blit.ui, blit.notify),
// timers (blit.defer) and programs run in the background (blit.system).
// docs/plugins.md lists it all. All of it is C++ (src/editor/luaapi.cpp): the Lua is
// the user's alone.
//
// None of this exists until there is a script to run: without init.lua and
// plugins there is no Lua at all, and a key costs what it did.
//
// Lua reports an error by jumping (longjmp) out of whatever C was running,
// and jumping out of a C++ function skips the destructors of its
// variables. So the functions Lua calls here never let it raise an error
// while one of theirs is alive: arguments are read with calls that cannot
// fail, and an error is raised by api<>() once the function has returned
// (see fail()). Lua is called from C++ only through script_call(), which is
// protected (lua_pcall, with a traceback) and timed: a call that runs longer
// than script.timeout_ms (script.input_timeout_ms on the way of typing) is
// stopped by the count hook, and a handler, timer or source that keeps
// failing is turned off (script_strike). blit --clean runs no Lua at all.
//
// The functions scripts call are in src/editor/luaapi.cpp. Messages (as
// blit.notify and blit itself send them) can be muted by kind.
#include "appcellinput.hpp"
#include "appcolour.hpp"
#include "appnotetable.hpp"
#include "appleader.hpp"
#include "appdebug.hpp"
#include "apphwscripts.hpp"
#include "appplugins.hpp"
#include "applibrary.hpp"
#include "appremote.hpp"
#include "appupdate.hpp"
#include "applua.hpp"
#include "luaapi.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "debugtext.hpp"
#include "appdiag.hpp"
#include "appscriptdocs.hpp"
#include "appscriptmarks.hpp"
#include "embcheck.hpp"
#include "streamtab.hpp"
#include "apptest.hpp"
#include "appgit.hpp"
#include "git.hpp"
#include "lsp.hpp"
#include "netlog.hpp"
#include <ctime>
#include "fsio.hpp"
#include "json.hpp"
#include <map>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "finder.hpp"
#include "folderopts.hpp"
#include "vfs.hpp"
#include <sys/stat.h>
#include "luma.hpp"
#include "paths.hpp"
#include "strutil.hpp"
#include "tree.hpp"
#include "trust.hpp"
#include "grammars.hpp"
#include "missing.hpp"
#include "look.hpp"
#include "paintnote.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "scriptdoc.hpp"
#include "scriptstore.hpp"
#include "scripttrace.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "tokens.hpp"
#include "wake.hpp"

namespace blit {

// ---------------------------------------------------------------- running scripts

// A Lua state, with the API in it; made the first time something needs one.
// Where plugins are: plugins/ in blit's data folder, or BLIT_PLUGIN_DIR
// (the drive suites' own, so that a plugin installed here maps no keys there).
void ScriptUi::unref(int& r) {
    if (L && r != LUA_NOREF && r != LUA_REFNIL) luaL_unref(L, LUA_REGISTRYINDEX, r);
    r = LUA_NOREF;
}

int ScriptUi::again(int r) {
    if (!L || r == LUA_NOREF || r == LUA_REFNIL) return r;
    lua_rawgeti(L, LUA_REGISTRYINDEX, r);
    return luaL_ref(L, LUA_REGISTRYINDEX);
}

std::string ScriptUi::chunk_name(const std::string& path) const {
    if (path == system_init_path()) return path;  // (the system's, by its whole path: that is how its settings are said to be its)
    for (const std::string* dir : {&config_dir, &data_dir})
        if (!dir->empty() && path.starts_with(*dir + "/")) return path.substr(dir->size() + 1);
    return tilde_path(path);
}

std::string ScriptUi::parse_wrong(const std::string& path) const {
    std::string text;
    if (!L || !fs_read(path, &text)) return {};
    std::string why;
    if (luaL_loadbufferx(L, text.data(), text.size(), ("@" + chunk_name(path)).c_str(), "t") != LUA_OK) {
        const char* msg = lua_tostring(L, -1);
        why = msg ? msg : "cannot load " + path;
    }
    lua_pop(L, 1);
    return why;
}

ScriptUi::~ScriptUi() {
    jobs.reset();
    if (L) {
        if (debug) debug->attach(nullptr);
        lua_sethook(L, nullptr, 0, 0);
        lua_close(L);
    }
}

std::string plugins_dir(const std::string& data_dir) {
    const char* e = std::getenv("BLIT_PLUGIN_DIR");
    return e && *e ? std::string(e) : data_dir + "/plugins";
}

// The Lua state's allocator: Lua's own underneath, each block counted, so
// that blit.memory can say what the scripts hold and a script that keeps
// growing is stopped at script.memory_mb rather than taking the machine's
// memory. A growing block that would pass the limit is refused (Lua then
// collects what it can, tries again, and raises "not enough memory", which
// script_call says in words), but only while a script runs (depth) and no
// API function of blit's is running inside it (g_in_api above where the
// call began): Lua's error would jump over that function's C++. What is
// allocated there is checked by the count hook instead (luaapi.cpp).
void* script_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    ScriptUi& s = *static_cast<ScriptUi*>(ud);
    const size_t old = ptr ? osize : 0;  // (no block: osize is the kind of object)
    if (nsize == 0) {
        s.mem_base(s.mem_base_ud, ptr, osize, 0);
        s.mem_used -= std::min(s.mem_used, old);
        return nullptr;
    }
    if (nsize > old && s.mem_limit && s.depth > 0 && script::g_in_api == s.api_floor && s.mem_used - old + nsize > s.mem_limit) {
        s.mem_refused = true;
        return nullptr;
    }
    void* p = s.mem_base(s.mem_base_ud, ptr, osize, nsize);
    if (p) {
        s.mem_used = s.mem_used - old + nsize;
        s.mem_peak = std::max(s.mem_peak, s.mem_used);
    }
    return p;
}

std::string script::script_memory_said(const ScriptUi& s, const std::string& who) {
    const size_t mb = s.mem_limit >> 20;
    return (who.empty() ? std::string("a script") : "the plugin " + who) + " used more than script.memory_mb (" + std::to_string(mb) + " MB)";
}

bool App::script_ensure() {
    if (script_ && script_->L) return true;
    if (!script_) script_ = std::make_shared<ScriptUi>();
    ScriptUi& s = *script_;
    if (s.config_dir.empty()) {
        s.init_path = init_path_.empty() ? default_init_path() : init_path_;
        s.config_dir = parent_of(s.init_path);
        s.data_dir = grammar_dir();
    }
    lua_State* L = luaL_newstate();
    if (!L) return false;
    s.L = L;
    *static_cast<App**>(lua_getextraspace(L)) = this;
    luaL_openlibs(L);
    if (s.debug) s.debug->attach(L);
    hook_set(L);
    // (debug.sethook would take away the hook that stops a script that runs
    // too long, script.timeout_ms: it says so instead. The rest of the
    // debug library stays, for tracebacks and the like.)
    if (lua_getglobal(L, "debug") == LUA_TTABLE) {
        lua_pushcfunction(L, [](lua_State* S) -> int { return luaL_error(S, "debug.sethook is not available in blit: its hook stops a script that runs longer than script.timeout_ms"); });
        lua_setfield(L, -2, "sethook");
    }
    lua_pop(L, 1);
    if (s.trace) script_mask();
    open_api(L);
    lua_pushlstring(L, s.config_dir.data(), s.config_dir.size());
    lua_setfield(L, -2, "config_dir");
    lua_pushlstring(L, s.data_dir.data(), s.data_dir.size());
    lua_setfield(L, -2, "data_dir");
    lua_pushstring(L, LUA_RELEASE);
    lua_setfield(L, -2, "lua_version");
    // (blit's own, "1.4.0", for a plugin to check what it may use: blit.has
    // says whether a table, a function or an event is there.)
    {
        const std::string v = version();
        lua_pushlstring(L, v.data(), v.size());
        lua_setfield(L, -2, "version");
    }
    lua_pushvalue(L, -1);
    lua_setglobal(L, "blit");
    s.api = luaL_ref(L, LUA_REGISTRYINDEX);
    // Where modules are found: lua/ beside init.lua, then each plugin's lua/.
    std::string paths = s.config_dir + "/lua/?.lua;" + s.config_dir + "/lua/?/init.lua;";
    const std::string plugdir = plugins_dir(s.data_dir);
    for (const FsEntry& e : fs_list(plugdir, FsLinks::kWorking))
        if (e.dir) paths += plugdir + "/" + e.name + "/lua/?.lua;" + plugdir + "/" + e.name + "/lua/?/init.lua;";
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "path");
    paths += str_at(L, -1);
    lua_pop(L, 1);
    lua_pushlstring(L, paths.data(), paths.size());
    lua_setfield(L, -2, "path");
    lua_pop(L, 1);
    // blit's own commands.
    auto own = [&](const char* name, const char* desc, std::function<void(const std::string&)> run, const char* nargs = "0") {
        ScriptUi::Command c;
        c.name = name;
        c.desc = desc;
        c.nargs = nargs;
        c.native = std::move(run);
        s.commands.push_back(std::move(c));
    };
    own("PlugInstall", "Fetch the plugins named with blit.plug() that are not there yet", [this](const std::string&) { plug_install(); });
    own("PlugUpdate", "Bring every plugin up to date (git pull), or the one named, and lock the commits they come to; :Reload then uses them", [this](const std::string& arg) { plug_update(std::string(str_trim(arg))); }, "?");
    own("PlugClean", "Move the plugins that no blit.plug() names to the Trash, once you have said yes", [this](const std::string&) { plug_clean(); });
    own("PlugList", "The plugins, and which are installed", [this](const std::string&) { plug_list(); });
    own("PlugRestore", "Every plugin back at the commit plugins.lock has", [this](const std::string&) { plug_restore(); });
    own("Reload", "Run init.lua and the plugins again from the start", [this](const std::string&) {
        if (script_) script_->reload = true;
    });
    plugins().plugin_commands();
    // (Counted from here on: what the setup above made is counted too, as
    // Lua's own count of it; nothing is refused until a script runs.)
    s.mem_base = lua_getallocf(L, &s.mem_base_ud);
    s.mem_used = s.mem_peak = static_cast<size_t>(lua_gc(L, LUA_GCCOUNT)) * 1024 + static_cast<size_t>(lua_gc(L, LUA_GCCOUNTB));
    s.mem_limit = static_cast<size_t>(cfg_.script_memory_mb) << 20;
    lua_setallocf(L, script_alloc, &s);
    return true;
}

// ---------------------------------------------------------------- plugins

// A program of blit's own run in the background; `done` hears how it ended,
// on the main thread. It goes on when the scripts start again: what waits
// for it (the updater, a pull request's tab) is no script's.
void App::script_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) {
    native_run(std::move(argv), std::move(cwd), std::move(done), false);
}

// The same for the plugins (git): ended with the scripts, as they name what
// is installed again as they start.
void App::plugin_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) {
    native_run(std::move(argv), std::move(cwd), std::move(done), true);
}

void App::native_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done, bool plugins) {
    if (!script_ensure()) return;
    ScriptUi& s = *script_;
    if (!s.jobs) {
        s.jobs = std::make_unique<Jobs>();
        s.jobs->set_notify([] {
            post_wake(Wake::kScript);
        });
        if (!env_settled_) s.jobs->hold();  // (started once blit's environment is set: App::init)
    }
    // (What of it goes to the network, in its log: curl's address (the
    // update check's), a plugin's git clone and pull.)
    if (!argv.empty() && argv[0] == "curl") {
        std::string words;
        for (const std::string& a : argv) words += a + " ";
        net_log(argv.size() > 3 && words.find("releases") != std::string::npos ? "update check" : "download", net_url_of(words));
    } else if (argv.size() > 1 && (argv[0] == "gh" || argv[0].ends_with("/gh"))) {
        net_log("GitHub (gh " + argv[1] + ")", "github.com");
    } else if (argv.size() > 1 && path_base(argv[0]) == "glab") {
        const GitStatus* st = git().status_known();
        const std::string host = st ? forge_host(st->origin) : std::string();
        net_log("GitLab (glab " + argv[1] + ")", host.empty() ? "gitlab.com" : host);
    } else if (argv.size() > 1 && argv[0] == "git" && (argv[1] == "clone" || argv[1] == "pull" || argv[1] == "fetch")) {
        std::string url;
        for (const std::string& a : argv)
            if (a.find("://") != std::string::npos || a.starts_with("git@")) url = a;
        net_log("plugin (git " + argv[1] + ")", url.empty() ? cwd : url);
    }
    // (git in a folder not trusted: none of what its own .git/config and hooks name run, git.hpp.)
    if (!argv.empty() && argv[0] == "git" && !cwd.empty()) {
        const std::vector<std::string> guard = git_guard("git", cwd);
        argv.insert(argv.begin() + 1, guard.begin(), guard.end());
    }
    JobSpec spec;
    // (gh's, glab's token, where the keychain keeps it: in its environment
    // alone, never its arguments; tokens.hpp.)
    // (Asked for on the job's thread: the keychain may wait for the person.)
    if (!argv.empty() && !tokens_named_in(argv[0]).empty())
        spec.late_env = [program = argv[0]](std::stop_token stop) { return token_env(program, nullptr, &stop); };
    spec.argv = std::move(argv);
    spec.cwd = std::move(cwd);
    const std::string words = program_words(spec.argv);
    const u64 id = s.jobs->start(std::move(spec));
    const u64 row = running_jobs().work(words, {"programs"}, [this, id] {
        if (script_ && script_->jobs) script_->jobs->stop(id);
    });
    s.native_jobs[id] = {carry_asked(std::move(done)), plugins, row};
}

// A program a plugin or init.lua began (blit.system, blit.http): a row of
// its own on the list of running jobs, until it is heard of no more.
void App::script_program(u64 id, const std::string& words, const std::string& host) {
    const std::string& owner = script_->job_calls[id].owner;
    running_jobs().begin({.name = words + (owner.empty() ? "" : " (" + owner + ")"),
                          .kind = "program",
                          .machine = host,
                          .live = [this, id] { return script_ && script_->job_calls.contains(id); },
                          .stop = [this, id] { script_program_stop(id); },
                          .quiet = true});
}

bool App::script_program_stop(u64 id) {
    if (!script_) return false;
    // (Another machine's: called off there; its end is told as one here is.)
    if (const auto there = script_->there_runs.find(id); there != script_->there_runs.end()) return there->second->cancel(), true;
    return script_->jobs && script_->jobs->stop(id);
}

bool App::script_has_command(std::string_view name) const {
    if (!script_) return false;
    for (const ScriptUi::Command& c : script_->commands)
        if (c.name == name) return true;
    return false;
}

// Each .lua file in a folder, run now (in order of name).
void App::script_run_dir(const std::string& dir) {
    for (const FsEntry& e : fs_list(dir, FsLinks::kWorking))
        if (!e.dir && e.name.ends_with(".lua")) script_file(dir + "/" + e.name);
}

// A plugin (a folder under blit's data folder): its lua/ to require from,
// and its plugin/*.lua run. Once.
void App::plugin_load(const std::string& name) {
    if (!script_ || !script_->L) return;
    plugins().plugin_load_dir(name, plugins_dir(script_->data_dir) + "/" + name, false);
}

// After init.lua: plugin/ beside it, then every plugin.
void App::script_plugins() {
    if (!script_ || !script_->L) return;
    const u32 fails = script_->load_fails;
    script_run_dir(script_->config_dir + "/plugin");
    if (script_ && script_->load_fails != fails) script_->init_failed = true;  // (a part of init.lua, in files of their own)
    for (const FsEntry& e : fs_list(plugins_dir(script_->data_dir), FsLinks::kWorking))
        if (e.dir) plugin_load(e.name);
}

namespace {

// What a program that failed said, or else how it ended.
std::string said_of(const std::string& out, const std::string& err, int code) {
    std::string t = err.empty() ? out : err;
    while (!t.empty() && (t.back() == '\n' || t.back() == ' ' || t.back() == '\r')) t.pop_back();
    while (!t.empty() && (t.front() == '\n' || t.front() == ' ')) t.erase(0, 1);
    return t.empty() ? "exited with code " + std::to_string(code) : t;
}

// (The time of day, in ms: what the events' record says.)
i64 wall_ms() { return static_cast<i64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

}  // namespace

// plugins.lock, beside init.lua: each plugin's commit, as :PlugInstall and
// :PlugUpdate leave it, so a new machine (or :PlugRestore) gets the very
// same code, not whatever the plugin's branch has by then. JSON, a member
// each: { "name": { "url": "...", "commit": "40 hex digits" } }, sorted, one
// a line, to be kept in git with init.lua.
namespace {
struct Locked {
    std::string url, commit;
};

// (Nothing locked where there is no file, or an empty one. False, with
// why, for one that cannot be read as it should be, a merge's marks left in
// it say: its commits are there still, so it is never written over.)
bool lock_read(const std::string& path, std::map<std::string, Locked>* out, std::string* why) {
    out->clear();
    if (!fs_kind(path)) return true;
    std::string text;
    json::Doc doc;
    if (!fs_read(path, &text)) return *why = "Cannot read " + path, false;
    if (str_trim(text).empty()) return true;
    if (!doc.parse(text) || !doc.root().is_object()) return *why = path + " is not JSON (marks of a merge left in it?): put it right first, it is left as it is", false;
    for (json::Value m : doc.root())
        if (m.is_object() && m["commit"].is_string()) (*out)[std::string(m.key())] = {std::string(m["url"].str()), std::string(m["commit"].str())};
    return true;
}

bool lock_write(const std::string& path, const std::map<std::string, Locked>& all, std::string* why) {
    std::string t = "{\n";
    size_t k = 0;
    for (const auto& [name, l] : all) {
        t += "  ";
        json::quote(t, name);
        t += ": { \"url\": ";
        json::quote(t, l.url);
        t += ", \"commit\": ";
        json::quote(t, l.commit);
        t += ++k < all.size() ? " },\n" : " }\n";
    }
    t += "}\n";
    return fs_write(path, t, why);
}

std::string short_commit(const std::string& c) { return c.substr(0, 7); }
}  // namespace

std::string App::plug_lock_path() const {
    const size_t slash = init_path_.rfind('/');
    return (slash == std::string::npos ? std::string(".") : init_path_.substr(0, slash)) + "/plugins.lock";
}

// A plugin's commit now, into plugins.lock (then `then`, with it, "" if git could not say, and whether it is in the file).
void App::plug_lock(const std::string& name, const std::string& url, const std::string& dir, std::function<void(const std::string&, bool)> then) {
    plugin_run({"git", "rev-parse", "HEAD"}, dir, [this, name, url, then](int code, const std::string& out, const std::string&) {
        std::string commit = code == 0 ? out : std::string();
        while (!commit.empty() && (commit.back() == '\n' || commit.back() == '\r' || commit.back() == ' ')) commit.pop_back();
        bool locked = false;
        if (!commit.empty()) {
            const std::string path = plug_lock_path();
            std::map<std::string, Locked> all;
            std::string why;
            if (!lock_read(path, &all, &why)) {
                notify(why, kError);
            } else {
                Locked& l = all[name];
                if (!url.empty()) l.url = url;
                l.commit = commit;
                locked = lock_write(path, all, &why);
                if (!locked) notify("Cannot write " + path + ": " + why, kError);
            }
        }
        if (then) then(commit, locked);
    });
}

// :PlugInstall: each plugin blit.plug() named that is not there yet, fetched
// with git: at its rev if it names one, else at the commit plugins.lock
// has for it (from the same place), else as its default branch is now; then
// the commit it is at, locked.
void App::plug_install() {
    if (!script_) return;
    const std::string plugdir = plugins_dir(script_->data_dir);
    std::map<std::string, Locked> locked;
    if (std::string why; !lock_read(plug_lock_path(), &locked, &why)) return notify("No plugin installed: " + why, kError);
    int wanted = 0;
    for (const ScriptUi::Plugin& p : script_->declared) {
        const std::string dir = plugdir + "/" + p.name;
        if (fs_kind(dir)) continue;
        ++wanted;
        std::string at = p.rev;
        if (auto it = locked.find(p.name); at.empty() && it != locked.end() && (it->second.url.empty() || it->second.url == p.url)) at = it->second.commit;
        plugin_run({"git", "clone", "--quiet", "--", p.url, dir}, {}, [this, p, dir, at](int code, const std::string& out, const std::string& err) {
            if (code != 0) return notify(p.name + ": " + said_of(out, err, code), kError);
            auto done = [this, p, dir](const std::string& how) {
                plug_lock(p.name, p.url, dir, [this, p, how](const std::string& commit, bool kept) {
                    plugin_load(p.name);
                    notify("Installed " + p.name + how + (commit.empty() ? "" : " (" + short_commit(commit) + (kept ? ", locked)" : ")")));
                });
            };
            if (at.empty()) return done("");
            plugin_run({"git", "checkout", "--quiet", at, "--"}, dir, [this, p, dir, at, done](int code2, const std::string& out2, const std::string& err2) {
                if (code2 != 0) {  // (not kept at another commit than the one asked for: the next start would run that)
                    std::error_code ec;
                    std::filesystem::remove_all(dir, ec);
                    return notify(p.name + ": not installed, " + at + " cannot be checked out: " + said_of(out2, err2, code2), kError);
                }
                done(" at " + (at == p.rev ? at : short_commit(at) + ", as plugins.lock has it"));
            });
        });
    }
    if (wanted == 0) notify("Every plugin named with blit.plug() is installed");
}

// :PlugUpdate [name]: git pull in each plugin's folder, or that one's (or, on no branch, to where
// its branch is now: plug_update_detached), and the commit it comes to
// locked; what changed said (the commits from, to).
void App::plug_update(const std::string& only) {
    if (!script_) return;
    std::map<std::string, Locked> locked;
    if (std::string why; !lock_read(plug_lock_path(), &locked, &why)) return notify("No plugin updated: " + why, kError);
    const std::string plugdir = plugins_dir(script_->data_dir);
    bool any = false;
    for (const FsEntry& e : fs_list(plugdir, FsLinks::kWorking)) {
        if (!only.empty() && e.name != only) continue;
        const std::string dir = plugdir + "/" + e.name;
        if (!e.dir || !fs_kind(dir + "/.git")) continue;
        any = true;
        const std::string name = e.name;
        const auto declared = std::ranges::find(script_->declared, name, &ScriptUi::Plugin::name);
        const std::string rev = declared == script_->declared.end() ? std::string() : declared->rev;
        plugin_run({"git", "rev-parse", "HEAD"}, dir, [this, name, dir, rev](int, const std::string& before, const std::string&) {
            const std::string was = short_commit(before);
            const auto moved = [this, name, dir, was](const std::string& why) {
                plug_lock(name, {}, dir, [this, name, was, why](const std::string& now, bool kept) {
                    const std::string is = short_commit(now);
                    notify(name + (is.empty() || is == was ? (why.empty() ? ": up to date" : why) : ": " + was + " to " + is + (kept ? " (locked)" : "")));
                });
            };
            plugin_run({"git", "symbolic-ref", "--quiet", "HEAD"}, dir, [this, name, dir, rev, moved](int on_branch, const std::string&, const std::string&) {
                if (on_branch != 0) return plug_update_detached(name, dir, rev, moved);
                plugin_run({"git", "pull", "--ff-only", "--quiet"}, dir, [this, name, moved](int code, const std::string& out, const std::string& err) {
                    if (code != 0) return notify(name + ": " + said_of(out, err, code), kError);
                    moved({});
                });
            });
        });
    }
    if (any) return;
    if (only.empty()) return notify("No plugins to update");
    if (fs_kind(plugdir + "/" + only)) return notify(only + " is not updated: its folder is not a git repository", kWarn);
    if (std::ranges::contains(script_->declared, only, &ScriptUi::Plugin::name)) return notify(only + " is not installed: :PlugInstall fetches it", kWarn);
    notify("No plugin " + only, kError);
}

// :PlugClean: the folders in the plugins folder that no blit.plug() names,
// listed, and once said yes to, taken out of blit and moved to the Trash;
// their commits leave plugins.lock.
void App::plug_clean() {
    if (!script_) return;
    // (What init.lua names is known only when it ran to its end.)
    if (opt_.clean || script_->init_failed) return notify(std::string("No plugin removed: ") + (opt_.clean ? "init.lua was not read (--clean)" : "init.lua stopped at an error, so what it names is not known"), kError);
    const std::string path = plug_lock_path();
    std::map<std::string, Locked> locked;
    if (std::string why; !lock_read(path, &locked, &why)) return notify("No plugin removed: " + why, kError);
    const std::string plugdir = plugins_dir(script_->data_dir);
    std::vector<std::string> gone;
    std::string list;
    for (const FsEntry& e : fs_list(plugdir, FsLinks::kWorking)) {
        if (!e.dir || e.name.starts_with(".") || std::ranges::contains(script_->declared, e.name, &ScriptUi::Plugin::name)) continue;
        gone.push_back(e.name);
        list += "\n" + e.name + (fs_kind(plugdir + "/" + e.name + "/.git") ? "" : " (not from git: put there by hand)");
    }
    if (gone.empty()) return notify("Every plugin there is named with blit.plug()");
    const std::string many = gone.size() == 1 ? "1 plugin" : std::to_string(gone.size()) + " plugins";
    if (!confirm("Move " + many + " to the Trash? No blit.plug() names " + (gone.size() == 1 ? "it" : "them") + ":\n" + list, "Remove")) return;
    std::string went;
    bool relock = false;
    for (const std::string& name : gone) {
        (void)plugins().plugin_unload(name);
        if (std::string why; !trash_here(plugdir + "/" + name, true, &why)) {
            notify(name + ": " + why, kError);
            continue;
        }
        went += (went.empty() ? "" : ", ") + name;
        relock = locked.erase(name) > 0 || relock;
    }
    if (std::string why; relock && !lock_write(path, locked, &why)) notify("Cannot write " + path + ": " + why, kError);
    if (!went.empty()) notify("Moved to the Trash: " + went);
}

// One at a commit and on no branch, as an install from plugins.lock, a rev
// or :PlugRestore leaves it: there is nothing to pull into. It goes to
// where the branch its rev names is now, or the default branch when it names
// none; a tag or a commit is where it stays. Commits made in its folder are
// not left behind: then it says so and stays.
void App::plug_update_detached(const std::string& name, const std::string& dir, const std::string& rev, std::function<void(const std::string&)> moved) {
    const auto git = [this, name, dir](std::vector<std::string> args, std::function<void(int, const std::string&)> then) {  // (what it could not do, for `then` to say or to try another way)
        args.insert(args.begin(), "git");
        plugin_run(std::move(args), dir, [then](int code, const std::string& out, const std::string& err) { then(code, code == 0 ? out : said_of(out, err, code)); });
    };
    const auto failed = [this, name](const std::string& why) { notify(name + ": " + why, kError); };
    const auto go = [git, failed, moved](const std::string& to, const std::string& why) {
        git({"for-each-ref", "--count=1", "--contains", "HEAD", "refs/remotes", "refs/tags"}, [git, failed, moved, to, why](int code, const std::string& refs) {
            if (code != 0) return failed(refs);
            if (refs.empty()) return failed("not updated: its folder has commits its remote does not");
            git({"checkout", "--quiet", "--detach", to, "--"}, [failed, moved, why](int code2, const std::string& said) {
                if (code2 != 0) return failed(said);
                moved(why);
            });
        });
    };
    git({"fetch", "--quiet", "origin"}, [git, failed, go, rev](int code, const std::string& said) {
        if (code != 0) return failed(said);
        const std::string to = "refs/remotes/origin/" + (rev.empty() ? std::string("HEAD") : rev);
        git({"rev-parse", "--quiet", "--verify", to + "^{commit}"}, [git, failed, go, rev, to](int none, const std::string&) {
            if (none == 0) return go(to, {});
            if (!rev.empty()) return go(rev, ": stays at " + rev + ", as blit.plug() names it");
            git({"remote", "set-head", "origin", "--auto"}, [failed, go, to](int code2, const std::string& said2) {  // (which one is its default was not kept)
                if (code2 != 0) return failed(said2);
                go(to, {});
            });
        });
    });
}

// :PlugRestore: each plugin back at the commit plugins.lock has (fetched
// first where the folder does not have it); one not there is for
// :PlugInstall, which fetches it at that commit.
void App::plug_restore() {
    if (!script_) return;
    const std::string path = plug_lock_path();
    std::map<std::string, Locked> locked;
    if (std::string why; !lock_read(path, &locked, &why)) return notify("No plugin restored: " + why, kError);
    if (locked.empty()) return notify("No plugins.lock (" + path + "): :PlugInstall and :PlugUpdate write it");
    const std::string plugdir = plugins_dir(script_->data_dir);
    int missing = 0;
    for (const auto& [name, l] : locked) {
        const std::string dir = plugdir + "/" + name;
        if (!fs_kind(dir + "/.git")) {
            ++missing;
            continue;
        }
        const std::string n = name, commit = l.commit;
        auto checkout = [this, n, dir, commit] {
            plugin_run({"git", "checkout", "--quiet", commit, "--"}, dir, [this, n, commit](int code, const std::string& out, const std::string& err) {
                if (code != 0) return notify(n + ": " + said_of(out, err, code), kError);
                notify(n + ": at " + short_commit(commit) + ", as plugins.lock has it (:Reload uses it)");
            });
        };
        plugin_run({"git", "cat-file", "-e", commit + "^{commit}"}, dir, [this, dir, checkout, n](int code, const std::string&, const std::string&) {
            if (code == 0) return checkout();
            plugin_run({"git", "fetch", "--quiet"}, dir, [this, checkout, n](int code2, const std::string& out2, const std::string& err2) {
                if (code2 != 0) return notify(n + ": " + said_of(out2, err2, code2), kError);
                checkout();
            });
        });
    }
    if (missing) notify(std::to_string(missing) + (missing == 1 ? " plugin" : " plugins") + " in plugins.lock not installed: :PlugInstall fetches them at its commits");
}

// :PlugList: those named, and whether each is there (- if not), and the others there.
void App::plug_list() {
    if (!script_ensure()) return;
    ScriptUi& s = *script_;
    const std::string plugdir = plugins_dir(s.data_dir);
    ScriptUi::Float f;
    f.id = s.next_float++;
    std::vector<std::string> seen;
    std::map<std::string, Locked> locked;
    if (std::string why; !lock_read(plug_lock_path(), &locked, &why)) f.lines.push_back(why);
    for (const ScriptUi::Plugin& p : s.declared) {
        seen.push_back(p.name);
        const auto l = locked.find(p.name);
        f.lines.push_back(std::string(fs_kind(plugdir + "/" + p.name) ? "  " : "- ") + p.name + "  " + p.url + (l != locked.end() ? "  locked at " + short_commit(l->second.commit) : ""));
    }
    for (const FsEntry& e : fs_list(plugdir, FsLinks::kWorking))
        if (e.dir && std::find(seen.begin(), seen.end(), e.name) == seen.end()) f.lines.push_back("  " + e.name + "  (not named: :PlugClean removes it)");
    if (f.lines.empty()) f.lines.push_back("No plugins (blit.plug() names them; they go in " + plugdir + ")");
    f.title = "Plugins (- not installed: :PlugInstall)";
    f.at = kAtCenter;
    f.doc = pane_->doc->id;
    f.cursor = pane_->doc->ed.cursor();
    s.floats.push_back(std::move(f));
    dirty_ = true;
}

// Calls the function under nargs arguments on the stack, protected and
// against the clock. Its results (nres) are left on the stack if it went
// well; if not, nothing is, the error is shown, and the answer is false.
bool App::script_call(int nargs, int nres, const char* what, float budget_ms) {
    ScriptUi& s = *script_;
    lua_State* L = s.L;
    if (script_waits()) {  // (another is stopped by the debugger: one runs at a time)
        lua_pop(L, nargs + 1);
        script_refused(what && *what ? what : "the script");
        return false;
    }
    const int base = lua_gettop(L) - nargs;
    // (Below the function, a copy of it, to name its plugin if it runs out
    // of memory: Lua's error for that has no traceback, and no place.)
    lua_pushvalue(L, base);
    lua_pushcfunction(L, script_error);
    lua_insert(L, base);
    lua_insert(L, base);
    const u64 began = now_ns(), held = script_held_ns_;
    const int floor = std::exchange(s.api_floor, script::g_in_api);
    s.mem_limit = static_cast<size_t>(cfg_.script_memory_mb) << 20;  // (the setting as it is now)
    if (s.depth == 0) open_see();  // (what was open before it: not its doing)
    if (s.depth++ == 0) {
        ++s.calls;
        s.task = s.acting = nullptr;  // (a call that was stopped may have left them)
        // (The hook that keeps the time put back each time, whatever a
        // script did with its own: debug.sethook is blit's, but a hook set
        // from C by a library would take its place.)
        hook_set(L);
        const bool short_one = budget_ms > 0 && budget_ms < cfg_.script_timeout_ms;
        s.limit = short_one ? "script.input_timeout_ms" : "script.timeout_ms";
        s.deadline = began + static_cast<u64>(short_one ? std::max(10.0f, budget_ms) : std::max(100.0f, cfg_.script_timeout_ms)) * 1'000'000;
    }
    s.mem_refused = false;
    std::string caller = std::move(s.called);
    lua_Debug from;
    lua_pushvalue(L, base);
    s.called = lua_isfunction(L, -1) && lua_getinfo(L, ">S", &from) && from.source ? from.source : "";
    std::string setup = std::exchange(s.setup_now, ScriptApi::setup_of_fn(L, base));  // (what it registers is that setup's)
    if (s.trace) s.trace->enter();
    const int rc = lua_pcall(L, nargs, nres, base + 1);
    s.setup_now = std::move(setup);
    const u64 took = now_ns() - began - (script_held_ns_ - held);  // (but while it was stopped by the debugger)
    if (s.trace) script_traced(base, what, took, rc != LUA_OK);
    s.called = std::move(caller);
    s.api_floor = floor;
    if (s.depth == 1) open_script(base, what);
    if (--s.depth == 0) {
        if (!s.stores.empty()) script_stores_leave(rc == LUA_OK);
        diag().slow_note(std::string("Lua") + (what && *what ? std::string(" (") + what + ")" : std::string()), took);
        if (s.debug) s.debug->call_ended();
        if (s.deadline && now_ns() > s.deadline) hook_set(L);  // (the timeout's hook at every instruction, back to its usual pace)
        s.deadline = 0;
        for (const u64 id : s.grouped)
            if (Doc* d = find_doc(id)) d->ed.end_group();
        s.grouped.clear();
    }
    lua_remove(L, base + 1);  // (the traceback)
    if (rc != LUA_OK && (rc == LUA_ERRMEM || (rc == LUA_ERRERR && s.mem_refused))) {
        // Out of script.memory_mb (or out of memory): no traceback ran, so
        // the words are blit's, naming the plugin the function was from.
        std::string who;
        lua_Debug at;
        if (!s.plugins.empty()) {
            lua_pushvalue(L, base);
            if (lua_getinfo(L, ">S", &at) && at.source && at.source[0] == '@') who = s.owner_of_source(at.source);
        }
        lua_settop(L, base - 1);
        lua_gc(L, LUA_GCCOLLECT);
        s.mem_refused = false;
        notify((what && *what ? std::string(what) + ": " : std::string()) + "stopped: " + script::script_memory_said(s, who), kError);
        return false;
    }
    lua_remove(L, base);  // (the function's copy)
    if (rc != LUA_OK) {
        const char* msg = lua_tostring(L, -1);
        const std::string said = (what && *what ? std::string(what) + ": " : std::string()) + (msg ? msg : "error");
        lua_pop(L, 1);
        // The box says what went wrong and where; the traceback is in :messages.
        const size_t tb = said.find("\nstack traceback:");
        notify(said.substr(0, tb), kError, tb == std::string::npos ? std::string() : said);
        return false;
    }
    return true;
}

// lua_pcall's message handler for a script's call: an error nothing in the
// script catches is the debugger's to stop at, where it was raised (not one
// of blit's own: out of time, out of memory); then the traceback.
int App::script_error(lua_State* L) {
    ScriptUi& s = *app_of(L)->script_;
    if (s.debug && !s.mem_refused && !(s.deadline && now_ns() > s.deadline) && lua_checkstack(L, 40)) s.debug->error(L, lua_tostring(L, 1));
    return traceback(L);
}

// The function called at `base`, for the trace: what it was called for,
// where it is, and what it took.
void App::script_traced(int base, const char* what, u64 took, bool failed) {
    ScriptUi& s = *script_;
    lua_Debug ar;
    ScriptTrace::Hook h;
    h.ns = took, h.failed = failed;
    lua_pushvalue(s.L, base);
    if (lua_isfunction(s.L, -1)) {
        lua_getinfo(s.L, ">S", &ar);
        if (ar.source && ar.source[0] == '@') h.owner = s.owner_of_source(ar.source), h.path = script_file_named(ar.source);
        h.place = ar.what[0] == 'C' ? "(built in)" : h.path.empty() ? ar.short_src : base_name(h.path);
        h.line = ar.linedefined > 0 ? static_cast<u32>(ar.linedefined) : 0;
    } else {
        lua_pop(s.L, 1);
    }
    s.trace->call(std::move(h), what && *what ? what : "a file or a line run", wall_ms());
}

// ---------------------------------------------------------------- stopped by the debugger

// The file a chunk is from, by its name in Lua: one script_file ran, or one
// `require` found (named by its path).
std::string App::script_file_named(const std::string& chunk) const {
    if (!script_ || chunk.size() < 2 || chunk[0] != '@') return {};
    if (const auto it = script_->chunk_files.find(chunk); it != script_->chunk_files.end()) return it->second;
    const std::string path = chunk.substr(1);
    if (path[0] == '/') return fs_kind(path) ? path : std::string();
    for (const std::string& dir : {script_->config_dir, script_->data_dir})
        if (fs_kind(dir + "/" + path)) return dir + "/" + path;
    return {};
}

// Every state's hook as the debugger needs it now (hook_set): the scripts'
// own and each task's. (Other coroutines' as they are resumed: LuaDebugger.)
void App::script_hooks() {
    if (!script_ || !script_->L) return;
    hook_set(script_->L);
    for (const auto& [co, owner] : script_->tasks) hook_set(co);
}

// A script can wait only where the window can run meanwhile: not while a
// frame is drawn or something else is under way that asks it for a value,
// nor before the window is there or once it goes.
bool App::script_can_hold(std::string* why) const {
    if (!running_) *why = "blit is ending";
    else if (!gpu_ || !pane_ || !font_) *why = "there is no window yet";
    else if (script_through_) *why = "blit was in the middle of showing what it gives, and cannot wait there";
    else return true;
    return false;
}

// The script that runs now is stopped (by the debugger, in Lua's hook): the
// window's loop runs from here, inside its call, until it is let go. What
// the call had under way is put aside as if none ran: its time limit (its
// time stands still), its undo step (what is typed now is not part of it),
// the window it was for.
void App::script_hold() {
    const std::shared_ptr<ScriptUi> keep = script_;
    ScriptUi& s = *keep;
    if (scope_) scope_->end();
    gpu_->release();
    for (const u64 id : std::exchange(s.grouped, {}))
        if (Doc* d = find_doc(id)) d->ed.end_group();
    const int depth = std::exchange(s.depth, 0), floor = s.api_floor, feeding = std::exchange(s.feeding, 0), unmapped = std::exchange(s.unmapped, 0), expanding = std::exchange(s.expanding, 0);
    const u64 deadline = std::exchange(s.deadline, 0);
    const char* const limit = s.limit;
    lua_State *const task = std::exchange(s.task, nullptr), *const acting = std::exchange(s.acting, nullptr);
    const bool replaying = std::exchange(s.replaying, false), starting = std::exchange(s.starting, false);
    // (init.lua run again on top of the defaults: the window goes on with the settings it had.)
    Config* const settings = std::exchange(script_cfg_, nullptr);
    if (settings) std::swap(cfg_, *settings);
    // (A tab closed meanwhile may be the one it is called for: kept until it returns.)
    std::vector<std::shared_ptr<Doc>> docs;
    for (const std::unique_ptr<Pane>& p : panes_) docs.insert(docs.end(), p->docs.begin(), p->docs.end());
    {
        const AskedScope nobody(user_asked_, false);
        s.held = true, s.going = false;
        s.held_at = s.debug ? s.debug->held_at() : std::string();
        const u64 began = now_ns();
        dirty_ = true;
        while (running_ && !s.going) {
            if (!run_rest_) {
                loop_once(-1);
                continue;
            }
#if BLIT_DEV
            run_script_items(*run_rest_, true);  // (the tests': what they do next, they do while it is stopped)
#endif
            if (s.going || !running_) break;
            std::fprintf(stderr, "script: over while a script of blit's is stopped at %s: it goes on\n", s.held_at.c_str());
            if (s.debug) s.debug->go_on();
            else s.going = true;
        }
        s.held = false;
        s.held_at.clear();
        const u64 held = now_ns() - began;
        script_held_ns_ += held;
        s.deadline = deadline ? deadline + held : 0;
        if (const auto it = s.sliced.find(task); it != s.sliced.end()) it->second.from += held, it->second.until += held;  // (nor of its slice)
    }
    if (settings) std::swap(cfg_, *settings), script_cfg_ = settings;
    s.depth = depth, s.api_floor = floor, s.feeding = feeding, s.unmapped = unmapped, s.expanding = expanding;
    s.limit = limit, s.task = task, s.acting = acting, s.replaying = replaying, s.starting = starting;
    if (!running_) {  // (blit ends: it is not waited for)
        if (s.debug) s.debug->give_up();
        s.deadline = 1;
    }
    if (s.L) s.seen = false;  // (where the cursor and the text are now is where it is told of changes from)
    dirty_ = true;
    post_wake(Wake::kScript);  // (what programs said meanwhile, and the wave rows that waited)
    post_wake(Wake::kWave);
}

void App::script_let_go() {
    if (script_) script_->going = true;
}

bool App::script_waits() const { return script_ && script_->held && script_->depth == 0; }

// Something of a script's was to run while one is stopped.
void App::script_refused(const std::string& what) {
    notify(what + " did not run: the scripts are stopped at " + script_->held_at + " (F5 lets them go on)", kWarn);
}

// A call of the debugger's own (a condition, what is typed in the console),
// on a state of its own: given as long as a script is, and the time of the
// call it is made in stands still meanwhile.
int App::script_pcall(lua_State* L, int nargs, int nres) {
    ScriptUi& s = *script_;
    const u64 began = now_ns(), deadline = s.deadline;
    const char* const limit = std::exchange(s.limit, "script.timeout_ms");
    const int floor = std::exchange(s.api_floor, script::g_in_api);
    s.mem_limit = static_cast<size_t>(cfg_.script_memory_mb) << 20;
    s.deadline = began + static_cast<u64>(std::max(100.0f, cfg_.script_timeout_ms)) * 1'000'000;
    s.mem_refused = false;
    lua_sethook(L, count_hook, LUA_MASKCOUNT, 10000);
    ++s.depth;
    const int rc = lua_pcall(L, nargs, nres, 0);
    if (--s.depth == 0) {
        if (!s.stores.empty()) script_stores_leave(rc == LUA_OK);
        for (const u64 id : std::exchange(s.grouped, {}))
            if (Doc* d = find_doc(id)) d->ed.end_group();
    }
    s.mem_refused = false;
    s.api_floor = floor, s.limit = limit;
    s.deadline = deadline ? deadline + (now_ns() - began) : 0;
    dirty_ = true;
    return rc;
}

// A handler's, a timer's or a completion or hover source's call counted:
// a function that fails (an error, or out of time) three times in a row is
// turned off, said once; and a plugin whose functions have failed ten
// times since it was loaded is unloaded (:PlugReload brings it back), so
// that a slow or broken one cannot keep blit slow or keep saying so.
// (`fails` is counted first and not touched again, and the owner's name is a
// copy: both are often a part of what the unloading takes away.)
bool App::script_strike(bool ok, u32& fails, std::string owner, const std::string& what) {
    if (ok) {
        fails = 0;
        return false;
    }
    if (!script_ || !script_->L || script_waits()) return false;  // (it did not run: another is stopped)
    ScriptUi& s = *script_;
    constexpr u32 kInARow = 3, kPluginMost = 10;
    const bool off = ++fails >= kInARow;
    if (!owner.empty() && s.plugin(owner) && ++s.plugin_fails[owner] == kPluginMost) {
        notify("The plugin " + owner + " kept failing (" + std::to_string(kPluginMost) + " errors or timeouts): unloaded; :PlugReload " + owner + " runs it again",
               kError);
        plugins().plugin_unload(owner);
    }
    if (!off) return false;
    const bool plugin = !owner.empty() && !ScriptUi::is_setup(owner);
    notify((owner.empty() ? std::string() : owner + ": ") + what + " failed " + std::to_string(kInARow) + " times in a row: turned off" +
               (plugin ? " (:PlugReload " + owner + " turns it back on)" : owner.empty() ? std::string(" (until the scripts are run again)") : std::string(" (until that file is run again)")),
           kError);
    return true;
}

// A file of Lua, run now. It is known by its path from the settings'
// folder or the data folder ("init.lua", "plugins/x/plugin/y.lua"), which
// is what errors in it say.
bool App::script_file(const std::string& path) {
    if (!script_ensure()) return false;
    ScriptUi& s = *script_;
    lua_State* L = s.L;
    std::string text;
    const auto kept = s.serving ? s.serving->find(path) : ScriptUi::Texts::const_iterator{};
    if (s.serving && kept != s.serving->end()) {  // (what it was, in place of one that failed)
        text = kept->second;
    } else if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[16384];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
        std::fclose(f);
    } else {
        notify("cannot read " + path, kError);
        ++s.load_fails;
        return false;
    }
    if (s.reading) (*s.reading)[path] = text;
    const std::string name = s.chunk_name(path);
    s.chunk_files["@" + name] = path;
    if (s.debug && s.debug->on()) dbg().debug_scripts_loading();  // (its lines may have moved since)
    if (luaL_loadbufferx(L, text.data(), text.size(), ("@" + name).c_str(), "t") != LUA_OK) {
        const char* msg = lua_tostring(L, -1);
        notify(msg ? msg : ("cannot load " + path), kError);
        lua_pop(L, 1);
        ++s.load_fails;
        return false;
    }
    const bool ok = script_call(0, 0, "");
    if (!ok && script_) ++script_->load_fails;
    return ok;
}

bool App::script_string(std::string_view code, const char* name) {
    if (!script_ensure()) return false;
    lua_State* L = script_->L;
    if (luaL_loadbufferx(L, code.data(), code.size(), name, "t") != LUA_OK) {
        const char* msg = lua_tostring(L, -1);
        notify(msg ? msg : "cannot load", kError);
        lua_pop(L, 1);
        return false;
    }
    return script_call(0, 0, "");
}

// Pushes a function of the API's by its name (one written in Lua, mostly).
bool App::script_api(const char* name) {
    lua_State* L = script_->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, script_->api);
    lua_pushstring(L, name);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (lua_isfunction(L, -1)) return true;
    lua_pop(L, 1);
    return false;
}

// ---------------------------------------------------------------- blit.build and blit.project

std::vector<std::string> App::script_hidden_builds() const {
    std::vector<std::string> out;
    if (script_)
        for (const ScriptUi::Hidden& h : script_->build_hidden) out.push_back(h.name);
    return out;
}

// The runners looked for: the built-in ones init.lua has not taken away, then its own.
std::vector<TestRunner> App::test_runners() {
    std::vector<TestRunner> out;
    for (const TestRunner& r : builtin_test_runners())
        if (!script_ || (!ScriptUi::hides(script_->test_hidden, r.name) && std::ranges::find(script_->test_runners, r.name, &ScriptUi::OwnRunner::name) == script_->test_runners.end()))
            out.push_back(r);
    if (script_) out.insert(out.end(), script_->test_runners.begin(), script_->test_runners.end());
    return out;
}

// The systems init.lua added (blit.build.add) that the folder has, and their tasks.
void App::script_build(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* tasks) {
    if (!script_ || !script_->L || script_->build_hooks.empty()) return;
    lua_State* const L = script_->L;
    auto push_args = [&] {
        lua_pushlstring(L, root.data(), root.size());
        lua_createtable(L, static_cast<int>(files.size()), 0);
        for (size_t i = 0; i < files.size(); ++i) {
            lua_createtable(L, 0, 2);
            lua_pushlstring(L, files[i].name.data(), files[i].name.size());
            lua_setfield(L, -2, "name");
            lua_pushstring(L, files[i].dir ? "dir" : "file");
            lua_setfield(L, -2, "type");
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
    };
    std::vector<BuildTask> first;
    const size_t n = script_->build_hooks.size();
    for (size_t i = 0; i < n; ++i) {
        if (!script_ || script_->L != L || i >= script_->build_hooks.size()) break;  // (a call started everything afresh, or took systems away)
        const ScriptUi::BuildHook h = script_->build_hooks[i];
        bool found = false;
        for (const std::string& f : h.files)
            for (const FsEntry& e : files) found |= e.name == f;
        const std::string what = "blit.build.add(\"" + h.name + "\")";
        if (!found && h.detect != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, h.detect);
            push_args();
            if (script_call(2, 1, what.c_str())) {
                found = lua_toboolean(L, -1);
                lua_pop(L, 1);
            }
        }
        if (!found || !script_ || script_->L != L) continue;
        std::vector<BuildTask> got = h.tasks;
        if (h.tasks_fn != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, h.tasks_fn);
            push_args();
            if (script_call(2, 1, what.c_str())) {
                got = script::tasks_at(L, -1, h.name);
                lua_pop(L, 1);
            }
        }
        for (BuildTask& t : got) t.system = h.name;
        // (One named as a built-in system is in place of it, as a test runner is.)
        if (std::none_of(script_->build_hooks.begin(), script_->build_hooks.begin() + static_cast<std::ptrdiff_t>(i), [&](const ScriptUi::BuildHook& o) { return o.name == h.name; }))
            std::erase_if(*tasks, [&](const BuildTask& t) { return t.system == h.name; });
        (h.first ? first : *tasks).insert((h.first ? first : *tasks).end(), got.begin(), got.end());
    }
    tasks->insert(tasks->begin(), first.begin(), first.end());
}

// The patterns init.lua gave (blit.build.matcher) that a run's output is
// read with: those named, or all of them when none is; "none": nothing in
// it is a problem. Null when there are none.
std::shared_ptr<const BuildMatchers> App::script_matchers(const std::vector<std::string>& names) {
    auto out = std::make_shared<BuildMatchers>();
    if (std::ranges::find(names, std::string("none")) != names.end()) {
        out->none = true;
        return out;
    }
    const Layered<ScriptUi::OwnMatcher> none;
    const Layered<ScriptUi::OwnMatcher>& have = script_ ? script_->build_matchers : none;
    for (const std::string& n : names)
        if (std::ranges::none_of(have, [&](const BuildMatcher& m) { return m.name == n; })) notify("No pattern called " + n + " (blit.build.matcher)", 1);
    for (const BuildMatcher& m : have)
        if (names.empty() || std::ranges::find(names, m.name) != names.end()) out->list.push_back(m);
    if (out->list.empty()) return nullptr;
    return out;
}

std::vector<ProjectKind> App::script_project_kinds() {
    std::vector<ProjectKind> out;
    const ScriptUi* s = script_ && script_->L ? script_.get() : nullptr;
    for (const ProjectKind& k : project_kinds())
        if (!s || !ScriptUi::hides(s->project_hidden, k.name)) out.push_back(k);
    if (s)
        for (const ScriptUi::ProjectHook& h : s->project_hooks) {
            ProjectKind k;
            k.name = h.name;
            k.description = h.description;
            k.fields = h.fields;
            k.scripted = true;
            std::erase_if(out, [&](const ProjectKind& o) { return o.name == k.name; });
            out.push_back(std::move(k));
        }
    return out;
}

// init.lua's kind of project made in dir (there already): create(dir, values) -> the file to open, a command to run.
bool App::script_project_create(const std::string& kind, const std::string& dir, const ProjectValues& values, std::string* open, std::string* then, std::string* err) {
    if (!script_ || !script_->L) return *err = "init.lua is not running", false;
    lua_State* const L = script_->L;
    int fn = LUA_NOREF;
    std::string build, test;
    for (const ScriptUi::ProjectHook& h : script_->project_hooks)
        if (h.name == kind) fn = h.create, build = h.build, test = h.test;
    if (fn == LUA_NOREF) return *err = "no kind of project called " + kind, false;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
    lua_pushlstring(L, dir.data(), dir.size());
    lua_createtable(L, 0, static_cast<int>(values.size()));
    for (const auto& [k, v] : values) {
        if (v == "true" || v == "false") lua_pushboolean(L, v == "true");
        else lua_pushlstring(L, v.data(), v.size());
        lua_setfield(L, -2, k.c_str());
    }
    if (!script_call(2, 2, ("blit.project.add(\"" + kind + "\")").c_str())) return *err = "its create function failed (:messages says why)", false;
    if (lua_type(L, -2) == LUA_TSTRING) *open = std::string(script::str_at(L, -2));
    if (lua_type(L, -1) == LUA_TSTRING) *then = std::string(script::str_at(L, -1));
    lua_pop(L, 2);
    // The kind's build and test commands: the Build tab's first tasks, as a
    // built-in kind's are (unless create wrote tasks of its own).
    const std::string tasks = dir + "/.blit/tasks.json";
    if ((!build.empty() || !test.empty()) && fs_kind(tasks) == 0) {
        std::string text = "{ \"tasks\": [";
        bool first = true;
        for (const auto& [label, command] : {std::pair<const char*, const std::string*>{"Build", &build}, {"Test", &test}}) {
            if (command->empty()) continue;
            text += first ? "\n  { \"label\": " : ",\n  { \"label\": ";
            json::quote(text, label);
            text += ", \"command\": ";
            json::quote(text, *command);
            text += " }";
            first = false;
        }
        text += "\n] }\n";
        std::string why;
        if (!fs_mkdirs(dir + "/.blit", &why) || !fs_write(tasks, text, &why)) return *err = "cannot write .blit/tasks.json: " + why, false;
    }
    return true;
}

// init.lua's blit.gpu.engines[host]: the commands of the GPU's tools on
// that machine ("here": this one), each a word or a list of words, by the
// tool's name ("rocprofv3", "rocprof_compute", "analyze"). Those not set
// are not in it.
std::map<std::string, std::vector<std::string>> App::script_gpu_engines(const std::string& host) {
    std::map<std::string, std::vector<std::string>> out;
    if (!script_ || !script_->L) return out;
    lua_State* const L = script_->L;
    const int top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, script_->api);
    if (lua_getfield(L, -1, "gpu") == LUA_TTABLE && lua_getfield(L, -1, "engines") == LUA_TTABLE && lua_getfield(L, -1, host.c_str()) == LUA_TTABLE) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_type(L, -2) == LUA_TSTRING) {
                std::vector<std::string> words;
                if (lua_type(L, -1) == LUA_TSTRING) words.emplace_back(script::str_at(L, -1));
                else words = script::strings_at(L, -1);
                if (!words.empty()) out[std::string(script::str_at(L, -2))] = std::move(words);
            }
            lua_pop(L, 1);
        }
    }
    lua_settop(L, top);
    return out;
}

// init.lua's blit.gpu.insns: the ISA tab's words of your own for the
// instructions whose names start with each key (the longest that does).
std::string App::script_gpu_insn(const std::string& mnemonic) {
    if (!script_ || !script_->L) return {};
    lua_State* const L = script_->L;
    const int top = lua_gettop(L);
    std::string best, said;
    lua_rawgeti(L, LUA_REGISTRYINDEX, script_->api);
    if (lua_getfield(L, -1, "gpu") == LUA_TTABLE && lua_getfield(L, -1, "insns") == LUA_TTABLE) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TSTRING) {
                const std::string key(script::str_at(L, -2));
                if (!key.empty() && mnemonic.starts_with(key) && key.size() > best.size()) best = key, said = std::string(script::str_at(L, -1));
            }
            lua_pop(L, 1);
        }
    }
    lua_settop(L, top);
    return said;
}

// blit[table][name] on the stack, if it is a function (as script_api).
bool App::script_lib(const char* table, const char* name) {
    lua_State* L = script_->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, script_->api);
    lua_getfield(L, -1, table);
    lua_remove(L, -2);
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, name);
        lua_remove(L, -2);
        if (lua_isfunction(L, -1)) return true;
    }
    lua_pop(L, 1);
    return false;
}

bool App::script_call_text(const char* table, const char* name, const std::string& text) {
    if (!script_ || !script_->L || !script_lib(table, name)) return false;
    lua_pushlstring(script_->L, text.data(), text.size());
    return script_call(1, 0, name);
}

// At startup: init.lua, then plugin/ beside it and the plugins'. Nothing
// at all when there are none of these.
void App::script_start() {
    if (opt_.clean) return;  // (blit --clean: no init.lua, no plugins, no overrides.conf)
    const std::string init_path = init_path_.empty() ? default_init_path() : init_path_;
    const std::string dir = parent_of(init_path);
    const std::string plugins = plugins_dir(grammar_dir());
    const std::string system = system_init_path();  // (the system's layer, under the user's: config.hpp)
    overrides_load();  // (data, not a script: read whether or not there is any Lua to run)
    if (!fs_kind(init_path) && !fs_kind(dir + "/plugin") && !fs_kind(ScriptApi::machine_file(*this, {})) && fs_list(plugins, FsLinks::kWorking).empty() && system.empty()) {
        profiles_check(false);
        if (!all_settings().empty()) cfg_ = make_config(all_settings());
        remote().settings();  // (overrides.conf's, as below)
        editing_settings();
        doc_library().sync();
        return;
    }
    if (!script_ensure()) return;
    ScriptUi& s = *script_;
    s.starting = true;
    s.init_stamp = file_stamp(s.init_path);
    ScriptUi::Texts texts;  // (what they are made from kept, should a later run fail: script_restart)
    s.reading = s.serving ? nullptr : &texts;
    s.init_failed = !system.empty() && system != s.init_path && !script_file(system);
    if (fs_kind(s.init_path) && !script_file(s.init_path)) s.init_failed = true;
    script_plugins();
    s.reading = nullptr;
    if (!s.init_failed && !s.serving) s.good[""] = std::move(texts);
    ScriptApi::setups_machine(*this);  // (this machine's own, over them)
    s.starting = false;
    profiles_check(false);  // (init.lua's blit.profile and overrides.conf's: which apply)
    if (!all_settings().empty()) cfg_ = make_config(all_settings());  // (all of them as one: see make_config())
    remote().settings();  // (before the next connection: its hello says the times, its bootstrap the agent's folder)
    editing_settings();
    doc_library().sync();
}

// Once the window is up: the first file was read, and blit has started.
void App::script_started(bool fresh) {
    if (!script_ || !script_->L) return;
    const std::vector<std::pair<char, std::string>> later = std::move(script_->later);
    script_->later.clear();
    for (const auto& [what, arg] : later) {
        if (!script_ || !script_->L) return;
        struct Replaying {  // (a script's still, for hardware_armed)
            ScriptUi* s;
            ~Replaying() { s->replaying = false; }
        } replaying{script_.get()};
        script_->replaying = true;
        std::string err;
        switch (what) {
            case 'c':
                if (cfg_.modal) vim_attach();
                vim_->ex(pane_->doc->ed, arg);
                vim_after(Vim::kHandled);
                break;
            case 'n':
                if (!cfg_.modal) break;
                vim_attach();
                vim_->keys(pane_->doc->ed, arg);
                vim_after(Vim::kHandled);
                break;
            case 'o': open_path(script_address(arg) ? arg.c_str() : full_path(arg).c_str()); break;
            case 'b': (void)builds().build_run_named(arg, true); break;
            default:
                if (!script_feed(arg, what == 'F', &err)) notify("blit.feed: " + err, kError);
                break;
        }
    }
    if (!pane_->doc->ed.path.empty()) script_opened(pane_->doc->id, fresh);
    script_event(kEvBufEnter, pane_->doc->id);
    script_event(kEvVimEnter, 0);
}

void App::script_dir(const std::string& dir) {
    project_script(dir);
    doc_library().sync();  // (its relative folders are the working folder's)
    script_event(kEvDirChanged, pane_->doc->id, {}, dir);
}

// The working folder changed: the project files of the one it was (their
// settings taken away), then the new one's: .blit/init.lua (committed with
// the project) and .blit/local.lua (the user's own, kept out of git: over
// it), each run if it is there (files of the user's own, as .blit/run.json
// is). They run once the folder is trusted, and as they were when it was
// (trust.hpp): until then they wait, and a message offers to trust it
// (trust_check, which offers it for what else of the folder's waits too:
// its tasks, its .venv, its git hooks, a folder on another machine's).
// Nothing of a folder on another machine is run: the user's own file for
// that machine is (machines/NAME.lua beside init.lua). All they set up goes
// with them (appsetups.cpp).
void App::project_script(const std::string& dir) {
    trust_projects_set(cfg_.trust_projects);
    trust_check(dir);
    if (opt_.clean) return;  // (blit --clean: no project scripts either)
    ScriptApi::setups_follow(*this, dir);
}

std::vector<LspServer> App::folder_lsp_servers(const std::string& folder) {
    const std::string* root = panel_root();
    if (folder.empty() || (root && folder == *root) || is_remote(folder)) return cfg_.lsp ? lsp_server_list(cfg_.lsp_servers) : std::vector<LspServer>();
    const bool ok = folder_scripts_ok(folder);
    // (What the list is made from: the folder's trust, its two files as
    // they are on disk, init.lua's and overrides.conf's settings.)
    std::string key = ok ? "trusted" : "not trusted";
    static constexpr const char* kFiles[] = {"/.blit/init.lua", "/.blit/local.lua"};
    for (const char* f : kFiles) {
        struct stat st{};
        if (::stat((folder + f).c_str(), &st) != 0) key += "|-";
        else key += "|" + std::to_string(st.st_size) + "@" + std::to_string(mtime_ns(st));
    }
    std::vector<ConfigSetting> settings = script_settings_;
    if (script_)
        for (const ScriptUi::Setup& x : script_->setups)  // (this machine's own: not the working folder's)
            if (x.kind == ScriptUi::Setup::kMachine) settings.insert(settings.end(), x.settings.begin(), x.settings.end());
    settings.insert(settings.end(), override_settings_.begin(), override_settings_.end());
    for (const ConfigSetting& c : settings) key += "\n" + c.key + "=" + c.value;
    FolderLsp& had = folder_lsp_[folder];
    if (had.key == key) return had.servers;
    had.key = std::move(key);
    if (ok)
        for (const char* f : kFiles) {
            std::string text, err;
            if (!fs_read(folder + f, &text, 1u << 20)) continue;
            std::vector<ConfigSetting> own = folder_lsp_settings(text, folder + f, &err);
            settings.insert(settings.end(), std::make_move_iterator(own.begin()), std::make_move_iterator(own.end()));
            if (!err.empty()) notify("Language servers of " + folder + ": " + err, 1);
        }
    const Config c = make_config(settings);
    had.servers = c.lsp ? lsp_server_list(c.lsp_servers) : std::vector<LspServer>();
    return had.servers;
}

// Every layer's settings, lowest first: the system's init.lua, init.lua
// and the plugins (script_settings_), this machine's own file, overrides.conf,
// the workspace's own, the theme and font profiles that apply now, then the
// project's .blit/init.lua (or the user's file for the machine the folder is
// on) and .blit/local.lua, and a temporary session's (ScriptUi::setups).
std::vector<const std::vector<ConfigSetting>*> ScriptApi::settings_layers(const App& a) {
    std::vector<const std::vector<ConfigSetting>*> out = {&a.script_settings_};
    const auto setups = [&](bool low) {
        if (a.script_)
            for (const ScriptUi::Setup& x : a.script_->setups)
                if ((x.kind == ScriptUi::Setup::kMachine) == low) out.push_back(&x.settings);
    };
    setups(true);
    for (const std::vector<ConfigSetting>* layer : {&a.override_settings_, &a.workspace_settings_, &a.profile_settings_}) out.push_back(layer);
    setups(false);
    return out;
}

std::vector<ConfigSetting> App::all_settings() const {
    std::vector<ConfigSetting> all;
    for (const std::vector<ConfigSetting>* layer : ScriptApi::settings_layers(*this)) all.insert(all.end(), layer->begin(), layer->end());
    return all;
}

std::string App::setting_from(const std::string& key) const {
    const std::vector<const std::vector<ConfigSetting>*> layers = ScriptApi::settings_layers(*this);
    for (auto list = layers.rbegin(); list != layers.rend(); ++list)
        for (auto it = (*list)->rbegin(); it != (*list)->rend(); ++it)
            if (it->key == key || (it->key == "theme" && (key == "theme.dark" || key == "theme.light"))) {  // (theme is both modes')
                std::string where = it->from;
                if (const size_t b = where.rfind("/.blit/"); b != std::string::npos) where = where.substr(b + 1);
                // (The layers: the system's file by its path, "system" before it;
                // init.lua's; the project's .blit/init.lua and .blit/local.lua's.)
                if (const std::string sys = system_init_path(); !sys.empty() && where.starts_with(sys + ":")) where = "system " + where;
                if (script_ && script_->session() && *list == &script_->setups.back().settings) where = std::string(ScriptUi::kSession) + (where.starts_with(":") || where == "command" ? "" : ", " + where);
                return where;
            }
    return {};
}

// The tasks of a plugin's ("": init.lua's; none: every one) cancelled: what
// each waits for called off, its <close> variables closed.
void App::script_tasks_cancel(const std::string* owner) {
    if (!script_ || !script_->L || script_->tasks.empty() || script_->depth > 0 || script_->held) return;
    lua_State* L = script_->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, script_->api);
    lua_getfield(L, -1, "async");
    lua_getfield(L, -1, "_cancel");
    lua_remove(L, -2);
    lua_remove(L, -2);
    if (owner) lua_pushlstring(L, owner->data(), owner->size());
    script_call(owner ? 1 : 0, 0, "blit.async");
}

// A script's function asked for something, as a task that runs a slice at a
// time (ScriptAccess::script_ask; ScriptUi::Slice).
void App::script_ask(int fn, const std::function<void(lua_State*)>& push, u64* run, std::function<void(const ScriptAnswer&)> done) {
    *run = 0;
    if (!script_ || !script_->L || script_->depth > 0) return;
    ScriptUi& s = *script_;
    lua_State* L = s.L;
    const u64 id = s.next_ask++;
    s.asks[id] = std::move(done);
    *run = id;
    if (!script_lib("async", "_ask")) return;
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
    push(L);
    if (script_call(3, 0, "blit.async") || !script_ || script_->L != L) return;
    // (It could not be begun, no memory left: that was said, and that is its answer.)
    if (const auto it = s.asks.find(id); it != s.asks.end()) {
        const auto told = std::move(it->second);
        s.asks.erase(it);
        ScriptAnswer a;
        a.id = id, a.how = ScriptAnswer::kFailed, a.why = "it could not be run";
        told(a);
    }
}

void App::script_ask_stop(u64 run) {
    if (!script_ || !script_->L || script_->depth > 0 || !script_->asks.contains(run) || !script_lib("async", "_ask_stop")) return;
    lua_pushinteger(script_->L, static_cast<lua_Integer>(run));
    script_call(1, 0, "blit.async");
}

// Everything scripts set up goes (keys, commands, handlers, timers, jobs,
// boxes), and the Lua state with it. Messages stay; so do, when the scripts
// start again (`again`), the programs blit runs for itself (script_run).
void App::script_shutdown(bool again) {
    if (!script_) return;
    ScriptUi& s = *script_;
    s.declared.clear();  // (what init.lua no longer names is not installed or listed)
    s.pick_fn = s.pick_items = s.pick_preview = LUA_NOREF;  // (a picker of a script's that is open shuts, without calling anything)
    find_drop_script();
    script_tasks_cancel(nullptr);
    for (const auto& [id, done] : std::exchange(s.asks, {})) {  // (any left: called off too)
        ScriptAnswer a;
        a.id = id;
        done(a);
    }
    s.sliced.clear();
    s.mark_sources.clear();
    s.doc_sources.clear();
    hw_scripts().scripts_gone();
    for (const auto& [id, j] : s.native_jobs)
        if (!again || j.plugins) running_jobs().end(j.row);
    if (again) std::erase_if(s.native_jobs, [&](const auto& j) { return j.second.plugins && (s.jobs->stop(j.first), true); });
    else s.native_jobs.clear();
    if (s.native_jobs.empty()) {
        if (s.jobs) s.jobs->stop_all();
        s.jobs.reset();  // (each waited for)
    } else {
        for (const auto& [id, calls] : s.job_calls)
            if (id < ScriptUi::kThereFirst) s.jobs->stop(id);
    }
    s.job_calls.clear();
    s.there_runs.clear();  // (each run called off, and waited for)
    {
        std::lock_guard lock(s.there_mu);
        s.there_events.clear();
    }
    std::erase_if(s.backlog, [&](const JobEvent& e) { return !s.native_jobs.contains(e.id); });
    s.maps.clear();
    command_keys_reset();  // (init.lua's blit.keys: set again as it runs)
    s.command_asks.clear();
    s.pending.clear();
    s.has_exact = false;
    s.commands.clear();
    s.handlers.clear();
    s.mask = 0;
    s.queue.clear();
    s.timers.clear();
    s.lives.clear();
    s.wave_translators.clear();
    s.serial_decoders.clear();
    s.debug_views.clear();
    s.build_hooks.clear();
    s.build_hidden.clear();
    s.build_matchers.clear();
    s.test_runners.clear();
    s.test_hidden.clear();
    s.project_hooks.clear();
    s.project_hidden.clear();
    s.snippets.clear();
    s.postfixes.clear();
    s.sources.clear();
    s.context_items.clear();
    s.tree_decos.clear();
    ++s.tree_gen;
    s.plugin_fails.clear();
    s.pipe_steps.clear();
    s.pipe_offers.clear();
    s.tasks.clear();
    s.task_projects.clear();
    s.project_files.clear();
    s.task = s.acting = nullptr;
    for (const auto& [ns, who] : s.diag_sets) build_forget(ScriptUi::kDiagIds | static_cast<u64>(ns));  // (blit.diagnostics.set's problems go with the scripts)
    s.diag_sets.clear();
    s.lsp_asks.clear();
    s.floats.clear();
    s.marks.clear();
    ++s.marks_gen, ++s.puts_gen;
    s.marks_unsorted.clear();
    s.namespaces.clear();
    s.pick_fn = s.pick_items = LUA_NOREF;
    s.seen = false;
    // (What the plugins made: the Lua state it was in goes. The panel on show goes back to Files.)
    s.plugins.clear();
    s.reload_wanted.clear();
    s.unload_wanted.clear();
    s.panels.clear();
    ++s.panels_gen;
    s.toolbar.clear();
    s.status_items.clear();
    ++s.status_gen;
    s.menu_keys.clear();
    ++s.menu_gen;
    s.ns_owners.clear();
    s.setting_owners.clear();
    s.vivado_said.clear();
    s.vivado_sync();
    s.tree_under.clear();
    s.setups.clear();
    s.setup_files.clear();
    s.setup_now.clear();
    s.setup_fns = LUA_NOREF;
    s.strays.clear();
    s.follow.reset();
    s.setups_again.clear();
    s.setups_changed = false;
    script_keys_ = false;
    script_modes_ = false;
    script_status_.clear();
    s.chunk_files.clear();
    if (s.debug) s.debug->attach(nullptr);
    if (s.L) lua_close(s.L);
    s.L = nullptr;
    s.api = LUA_NOREF;
    dirty_ = true;
}

// init.lua and the plugins again, from the start, with the settings they
// make on top of the settings file's.
void App::script_restart() {
    if (script_) {
        if (script_->depth > 0 || script_->held) {  // (not from inside a script: when it has finished)
            script_->reload = true;
            return;
        }
        script_->reload = false;
    }
    // An init.lua that does not parse changes nothing; one that fails as it
    // runs gives way to what there was, run again (ScriptUi::good).
    const bool had = script_ && script_->L && script_->good.contains("");
    std::vector<std::string> files;
    if (had) {
        files = {system_init_path(), script_->init_path};
        for (const FsEntry& e : fs_list(script_->config_dir + "/plugin", FsLinks::kWorking))
            if (!e.dir && e.name.ends_with(".lua")) files.push_back(script_->config_dir + "/plugin/" + e.name);
    }
    if (had)
        for (const std::string& path : files) {
            const std::string wrong = path.empty() || !fs_kind(path) ? std::string() : script_->parse_wrong(path);
            if (wrong.empty()) continue;
            script_->init_stamp = file_stamp(script_->init_path);
            script_->announce = false;
            script_->init_failed = true;  // (what it names now is not known: PlugClean)
            notify(wrong, kError);
            return notify("init.lua was not run: what was set up before stays", kWarn);
        }
    const std::string folder = script_ ? std::string(script_->follow.value_or(script_->setup_dir)) : std::string();
    if (script_ && script_->session()) notify("The temporary session has ended: the scripts are run again");
    const bool built = script_ && !(script_->build_hooks.empty() && script_->build_hidden.empty() && script_->build_matchers.empty());
    const bool tested = script_ && !(script_->test_runners.empty() && script_->test_hidden.empty());
    script_shutdown(true);
    if (built) build_changed();  // (what the scripts no longer add, or no longer take away, shows)
    if (tested) testing().tests_changed();
    script_settings_.clear();
    script_profiles_.clear();  // (blit.profile's: made again as init.lua runs)
    const u32 errors = script_ ? script_->errors : 0;
    // init.lua starts again from the defaults (what it no longer sets goes
    // back to them); what it ends with is then put into effect at once.
    Config now = cfg_;
    cfg_ = make_config();
    script_cfg_ = &now;
    script_start();  // (its settings go straight into cfg_ while it starts)
    if (had && script_ && script_->init_failed) {
        script_shutdown(true);
        script_settings_.clear();
        script_profiles_.clear();
        cfg_ = make_config();
        script_->serving = &script_->good[""];
        script_start();
        script_->serving = nullptr;
        script_->init_failed = true;
        script_->announce = false;
        notify("init.lua failed: what was set up before stays", kWarn);
    }
    script_cfg_ = nullptr;
    Config next = std::move(cfg_);
    cfg_ = std::move(now);
    apply_config(std::move(next));
    if (script_ && script_->L) {
        script_event(kEvBufEnter, pane_->doc->id);
        script_event(kEvVimEnter, 0);
    }
    // (The project's file again: its settings, and what else it sets up, were in the state that went.)
    project_lua_.clear();
    if (!opt_.clean) ScriptApi::setups_follow(*this, folder, true);
    // Saved in blit: what came of it. (A line that is wrong has said so, with its number.)
    if (script_ && std::exchange(script_->announce, false) && script_->errors == errors) notify("Settings applied");
    settings_relay();  // (the settings screen shows what they are now)
}

// A setting from a script: checked, kept (it is made again on top of the
// settings file whenever that is read), and put into effect.
std::string App::script_set(const std::string& key, const std::string& value, const std::string& from) {
    // (A setup's: a layer of its own. What is typed while a temporary session is on is the session's.)
    std::string by = script_ ? std::exchange(script_->setting_by, {}) : std::string();
    if (by.empty() && script_ && script_->L && script_->depth > 0) by = ScriptApi::setting_setup(script_->L);  // (by way of a command: blit.cmd("set ..."))
    ScriptUi::Setup* setup = by.empty() ? nullptr : script_->setup(by);
    if (by.empty() && script_ && script_->session() && script_->depth == 0 && (from == ":set" || from == "command")) setup = &script_->setups.back();
    // (Whether folders are trusted is the user's to say, never a folder's own.)
    if (key == "trust.projects" && (setup ? setup->of_folder() : !by.empty())) return "trust.projects is yours to set (init.lua), not a project's";
    if (!by.empty() && !setup) return {};  // (of a setup that is gone: nothing to set)
    const bool starting = script_ && script_->starting;
    if (starting) {
        // While init.lua runs: straight in (a wrong one changes nothing),
        // so that what it reads back is what it set. They are all made
        // again as one when it is done (script_start()).
        const std::string wrong = config_set(cfg_, {key, value, from});
        if (!wrong.empty()) return wrong;
    } else {
        Config probe = cfg_;
        const std::string wrong = config_set(probe, {key, value, from});
        if (!wrong.empty()) return wrong;
    }
    std::vector<ConfigSetting>& list = setup ? setup->settings : script_settings_;
    std::erase_if(list, [&](const ConfigSetting& c) { return c.key == key; });
    list.push_back({key, value, from});
    if (!starting) apply_config(make_config(all_settings()));
    return {};
}

// Messages: in a box at the bottom right, with Vim's modes on or off (the
// bottom line is Vim's own, for what its commands say); and on the
// standard error, and in the list :messages shows.
void App::notify(const std::string& text, int level, const std::string& detail) {
    const std::string& full = detail.empty() ? text : detail;
    std::fprintf(stderr, "blit: %s\n", full.c_str());
    keep_message(full, level);
    ScriptUi& s = *script_;
    if (level == kError) ++s.errors;
    if (!cfg_.notify_muted.empty() && notify_muted(text)) return;  // (muted: in the history only)
    const bool note = progress_note(text, level, detail);
    if (!note && message_hold(level)) return;  // (presenting, and nobody asked: in the history only)
    a11y_say(text, level == kError);  // (a screen reader reads it out)
    // A note of what is under way: the status bar's progress says it, not a
    // box, for as long as the work goes on (what is said after one that is
    // no such note takes down those whose work is over, or not known of: it
    // is what they came to).
    if (note) {
        running_jobs().note(text);
        dirty_ = true;
        return;
    }
    running_jobs().said_other();
    {
        ScriptUi::Toast t;
        t.text = text;
        t.level = level;
        t.asked = user_asked_;
        // An offer to install a program this says is missing ("neocmakelsp
        // is not installed on this Mac [Install]") is this toast's button:
        // one toast, in these fuller words.
        for (size_t i = 0; i < s.toasts.size(); ++i) {
            const ScriptUi::Toast& o = s.toasts[i];
            if (o.action != "Install" || !o.act) continue;
            const size_t cut = o.text.find(" not installed on ");
            const size_t verb = cut == std::string::npos ? cut : o.text.rfind(' ', cut - 1);
            if (verb == std::string::npos) continue;
            const std::string program = o.text.substr(0, verb), host = o.text.substr(cut + 18);
            if (!toast_says_missing(text, program, host == machine_name({}) ? std::string() : host)) continue;
            t.action = o.action;
            t.act = o.act;
            t.level = std::max(level, static_cast<int>(kWarn));
            s.toasts.erase(s.toasts.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
        // (The same said again while it is on show: one toast, counted, its
        // time begun again.)
        for (size_t i = 0; i < s.toasts.size(); ++i)
            if (s.toasts[i].text == t.text && s.toasts[i].level == t.level && !t.act) {
                t = std::move(s.toasts[i]);
                ++t.times;
                t.until = 0;
                t.font = ~0u;
                t.ui_lines.clear();
                s.toasts.erase(s.toasts.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        s.toasts.push_back(std::move(t));
        toast_room();  // (more go to :messages, kept there already)
    }
    dirty_ = true;
}

// A message with a button on it ("Debug the core"), in a box whatever its
// length, as an offer to install is.
void App::notify_act(const std::string& text, int level, const std::string& action, std::function<void()> act) {
    std::fprintf(stderr, "blit: %s\n", text.c_str());
    keep_message(text, level);
    if (message_hold(level)) return offer_keep(text, action, std::move(act));
    a11y_say(text + " (" + action + ": Press the message's button)", level >= kError);
    ScriptUi& s = *script_;
    std::erase_if(s.toasts, [&](const ScriptUi::Toast& t) { return t.text == text; });
    ScriptUi::Toast t;
    t.text = text;
    t.level = level;
    t.action = action;
    t.act = std::move(act);
    t.asked = user_asked_;
    s.toasts.push_back(std::move(t));
    toast_room();
    dirty_ = true;
}

void App::unnotify_starting(const std::string& start) {
    if (!script_) return;
    if (std::erase_if(script_->toasts, [&](const ScriptUi::Toast& t) { return t.text.starts_with(start); })) dirty_ = true;
    running_jobs().note_off([&](const std::string& t) { return t.starts_with(start); });
}

void App::unnotify(const std::string& text) {
    if (!script_) return;
    if (std::erase_if(script_->toasts, [&](const ScriptUi::Toast& t) { return t.text == text; })) dirty_ = true;
    running_jobs().note_off([&](const std::string& t) { return t == text; });
}

// Whether a message is a note of what is under way: information, one line
// ending in an ellipsis, with nothing more to it (status.quiet_progress:
// off, every message a box as before).
bool App::progress_note(const std::string& text, int level, const std::string& detail) const {
    return cfg_.quiet_progress && level == kInfo && detail.empty() && text.size() > 3 && text.ends_with("\xE2\x80\xA6") && text.find('\n') == std::string::npos;
}

// A line for the list :messages shows (and nowhere else: Vim's errors,
// which the bottom line has said).
void App::keep_message(const std::string& text, int level) {
    if (!script_) script_ = std::make_shared<ScriptUi>();
    ScriptUi& s = *script_;
    s.messages.push_back(text);
    ++s.messages_said;
    s.message_levels.resize(s.messages.size() - 1, kInfo), s.message_levels.push_back(level);
    s.message_times.resize(s.messages.size() - 1, 0), s.message_times.push_back(static_cast<i64>(std::time(nullptr)) * 1000);
    dirty_ = true;
    if (s.messages.size() > 200) {
        s.messages.erase(s.messages.begin());
        s.message_levels.erase(s.message_levels.begin());
        s.message_times.erase(s.message_times.begin());
    }
}

// The messages kept (the last 40, each whole), in a box of their own
// (:messages, "Show the messages", a cut message's "All of it").
void App::messages_show() {
    if (!script_ || script_->messages.empty()) {
        if (cfg_.modal) vim_->say("No messages");
        else notify("No messages");
        return;
    }
    if (!script_ensure()) return;
    ScriptUi& s = *script_;
    ScriptUi::Float f;
    f.id = s.next_float++;
    const size_t from = s.messages.size() > 40 ? s.messages.size() - 40 : 0;
    for (size_t i = from; i < s.messages.size(); ++i)
        for (std::string& l : split_lines(s.messages[i])) f.lines.push_back(std::move(l));
    f.title = "Messages";
    f.at = kAtCenter;
    f.doc = pane_->doc->id;
    f.cursor = pane_->doc->ed.cursor();
    s.floats.push_back(std::move(f));
    dirty_ = true;
}

bool App::message_said(const std::string& text) const {
    if (!script_) return false;
    for (const std::string& m : script_->messages)
        if (m.find(text) != std::string::npos) return true;
    return false;
}

// ---------------------------------------------------------------- keys

char App::script_mode_char() const {
    if (!cfg_.modal) return 'i';
    switch (vim_->mode()) {
        case Vim::kInsert: return 'i';
        case Vim::kReplace: return 'R';
        case Vim::kVisual: return 'v';
        case Vim::kVisualLine: return 'V';
        case Vim::kVisualBlock: return 'b';
        case Vim::kCommand: return 'c';
        default: return vim_->pending() ? 'o' : 'n';
    }
}

namespace {

u8 map_mode_of(char m) {
    switch (m) {
        case 'i':
        case 'R': return Keymaps::kInsert;
        case 'v':
        case 'V':
        case 'b': return Keymaps::kVisual;
        case 'c': return Keymaps::kCommand;
        case 'o': return Keymaps::kPending;
        default: return Keymaps::kNormal;
    }
}

}  // namespace

// A key press as a mapping's key. False for a key that is not one (Shift
// alone), and for a character with no Ctrl, Option or Cmd: that comes as
// typed text, and is looked at then.
bool map_key_of(const SDL_KeyboardEvent& k, MapKey* out) {
    MapKey m;
    if (k.mod & SDL_KMOD_CTRL) m.mods |= MapKey::kCtrl;
    if (k.mod & SDL_KMOD_ALT) m.mods |= MapKey::kAlt;
    if (k.mod & SDL_KMOD_GUI) m.mods |= MapKey::kCmd;
    if (k.mod & SDL_KMOD_SHIFT) m.mods |= MapKey::kShift;
    switch (k.key) {
        case SDLK_ESCAPE: m.kind = MapKey::kEsc; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: m.kind = MapKey::kEnter; break;
        case SDLK_BACKSPACE: m.kind = MapKey::kBackspace; break;
        case SDLK_TAB: m.kind = MapKey::kTab; break;
        case SDLK_LEFT: m.kind = MapKey::kLeft; break;
        case SDLK_RIGHT: m.kind = MapKey::kRight; break;
        case SDLK_UP: m.kind = MapKey::kUp; break;
        case SDLK_DOWN: m.kind = MapKey::kDown; break;
        case SDLK_HOME: m.kind = MapKey::kHome; break;
        case SDLK_END: m.kind = MapKey::kEnd; break;
        case SDLK_PAGEUP: m.kind = MapKey::kPageUp; break;
        case SDLK_PAGEDOWN: m.kind = MapKey::kPageDown; break;
        case SDLK_DELETE: m.kind = MapKey::kDelete; break;
        default:
            if (k.key >= SDLK_F1 && k.key <= SDLK_F12) {
                m.kind = MapKey::kFn;
                m.ch = k.key - SDLK_F1 + 1;
                break;
            }
            if (k.key >= SDLK_F13 && k.key <= SDLK_F24) {
                m.kind = MapKey::kFn;
                m.ch = k.key - SDLK_F13 + 13;
                break;
            }
            if (k.key < 0x20 || k.key >= 0x40000000) return false;
            if (!(m.mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd))) return false;
            m.kind = MapKey::kChar;
            m.ch = k.key;
            break;
    }
    *out = m;
    return true;
}

// And back: the press a mapping's key stands for.
SDL_KeyboardEvent press_of(const MapKey& m) {
    SDL_KeyboardEvent e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.down = true;
    e.mod = (m.mods & MapKey::kCtrl ? SDL_KMOD_LCTRL : 0) | (m.mods & MapKey::kAlt ? SDL_KMOD_LALT : 0) | (m.mods & MapKey::kCmd ? SDL_KMOD_LGUI : 0) |
            (m.mods & MapKey::kShift ? SDL_KMOD_LSHIFT : 0);
    static const SDL_Keycode named[] = {0, SDLK_ESCAPE, SDLK_RETURN, SDLK_BACKSPACE, SDLK_TAB, SDLK_LEFT, SDLK_RIGHT, SDLK_UP, SDLK_DOWN, SDLK_HOME, SDLK_END, SDLK_PAGEUP, SDLK_PAGEDOWN, SDLK_DELETE};
    if (m.kind == MapKey::kFn) e.key = m.ch <= 12 ? SDLK_F1 + m.ch - 1 : SDLK_F13 + m.ch - 13;
    else if (m.kind != MapKey::kChar) e.key = named[m.kind];
    else e.key = m.ch >= 'A' && m.ch <= 'Z' ? m.ch + 32 : m.ch;
    return e;
}

// A key press, before anything else has it. True if a mapping took it (or
// may: it is waiting for the keys after it).
bool App::script_key(const SDL_KeyboardEvent& k) {
    ScriptUi& s = *script_;
    if (s.unmapped || find_open_ || panel_has_keyboard() || (cfg_.modal && vim_->awaiting_char())) return false;
    MapKey key;
    if (!map_key_of(k, &key)) return false;
    if (!s.pending.empty() && !s.pending_context.empty()) return false;  // (a context's keys under way)
    if (s.pending.empty() && !s.maps.starts(map_mode_of(script_mode_char()), key)) return false;
    s.pending_context.clear();
    ScriptUi::Pending p;
    p.key = key;
    p.down = true;
    p.ev = k;
    if (!script_take(std::move(p))) return false;
    // Option and a letter type a character as well: it belongs to this
    // press. (Nothing else does: with Cmd or Ctrl, or a key that is not a
    // character's, the text that comes next is the next key's.)
    script_drop_text_ = key.kind == MapKey::kChar && (key.mods & MapKey::kAlt) && !(key.mods & (MapKey::kCmd | MapKey::kCtrl));
    return true;
}

// What has the keyboard, as a mapping's context names it: a side panel
// tab ("files", "git", ..., or a plugin's panel by its id), a terminal's tab,
// a tab of another kind; "" for the text.
std::string App::key_context() const {
    if (find_open_) return "finder";
    if (panel_has_keyboard()) {
        bool open = false;
        std::string tab;
        int cols = 0;
        panel_session(&open, &tab, &cols);
        if (tab.starts_with("plugin:")) return tab.substr(7);
        for (char& c : tab) c = static_cast<char>(std::tolower(static_cast<u8>(c)));
        return tab;
    }
    const Doc& d = *pane_->doc;
    if (d.term) return "terminal";
    if (d.wave) return "wave";
    if (d.image) return "image";
    if (d.pdf) return "pdf";
    if (d.table) return "table";
    if (d.pcap) return "capture";
    if (d.prof) return "profile";
    return {};
}

// A key press where a context's mappings may have it (before the panel, the
// terminal or the tab's own keys see it). A character without Ctrl, Option
// or Cmd is looked at here too, as its key: a panel and a terminal take keys,
// not text, and the text it brings is dropped with it (and put back if no
// mapping was it).
bool App::script_context_key(const SDL_KeyboardEvent& k) {
    ScriptUi& s = *script_;
    if (s.unmapped || !s.maps.any_context() || (!s.pending.empty() && s.pending_context.empty())) return false;
    const std::string ctx = key_context();
    if (ctx.empty() || ctx == "finder") return false;
    if (!s.pending.empty() && s.pending_context != ctx) return false;
    MapKey key;
    bool plain = false;
    if (!map_key_of(k, &key)) {
        if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || k.key < 0x20 || k.key >= 0x7f) return false;
        const bool shift = k.mod & SDL_KMOD_SHIFT;
        if (shift && !(k.key >= 'a' && k.key <= 'z')) return false;  // (what Shift makes of a sign is the keyboard's)
        key = MapKey{};
        key.ch = shift ? k.key - 32 : k.key;
        plain = true;
    }
    if (s.pending.empty()) {
        std::vector<MapKey> one{key};
        if (s.maps.match(0, one, nullptr, pane_->doc->id, ctx) == Keymaps::kNone) return false;
    }
    s.pending_context = ctx;
    ScriptUi::Pending p;
    p.key = key;
    p.down = true;
    p.ev = k;
    if (!script_take(std::move(p))) return false;
    script_drop_text_ = plain || (key.kind == MapKey::kChar && (key.mods & MapKey::kAlt) && !(key.mods & (MapKey::kCmd | MapKey::kCtrl)));
    return true;
}

// The text a press that a mapping took typed as well.
void App::script_dropped(const char* text) {
    if (script_ && !script_->pending.empty() && script_->pending.back().down) script_->pending.back().text += text;
}

// Typed text, before it goes anywhere. True if the mappings had it.
bool App::script_text(const char* text) {
    ScriptUi& s = *script_;
    if (s.unmapped || find_open_ || panel_has_keyboard()) return false;
    const size_t n = std::strlen(text);
    if (n == 0) return false;
    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(text), n);
    if (d.len < n) {
        // Several characters at once (an input method, a paste): one at a
        // time, each in the mode the ones before it left.
        for (size_t i = 0; i < n;) {
            const u32 len = decode_utf8(reinterpret_cast<const u8*>(text) + i, n - i).len;
            const std::string one(text + i, len);
            i += len;
            if (!script_ || !script_->L) {
                on_text(one.c_str());
                continue;
            }
            if (!script_text(one.c_str())) {
                ++script_->unmapped;
                typed_text(one.c_str());
                if (script_) --script_->unmapped;
            }
        }
        return true;
    }
    if (cfg_.modal && vim_->awaiting_char()) return false;
    if (!s.pending.empty() && !s.pending_context.empty()) return false;
    s.pending_context.clear();
    ScriptUi::Pending p;
    p.key.ch = d.cp;
    if (s.pending.empty() && !s.maps.starts(map_mode_of(script_mode_char()), p.key)) return false;
    p.text = text;
    return script_take(std::move(p));
}

// The keys a mapping is waiting on the rest of (the leader, and what came
// after it), in Vim's notation: shown on the bottom line as Vim's own
// pending keys are.
std::string App::script_pending_keys() const {
    if (!script_ || script_->pending.empty()) return {};
    std::vector<MapKey> keys;
    for (const ScriptUi::Pending& p : script_->pending) keys.push_back(p.key);
    return key_notation(keys);
}

// One more key for the mappings. False: no mapping starts with the keys
// waiting and this one, which was the only one (it goes on as it is).
bool App::script_take(ScriptUi::Pending p) {
    ScriptUi& s = *script_;
    s.pending.push_back(std::move(p));
    script_keys_ = true;
    return script_match(false);
}

// What the keys waiting add up to. `late`: no more are coming in time.
bool App::script_match(bool late) {
    ScriptUi& s = *script_;
    std::vector<MapKey> keys;
    for (const ScriptUi::Pending& p : s.pending) keys.push_back(p.key);
    const u8 mode = map_mode_of(script_mode_char());
    const Keymaps::Map* m = nullptr;
    const Keymaps::Match r = s.maps.match(mode, keys, &m, pane_->doc->id, s.pending_context);
    if (r == Keymaps::kExact || (r == Keymaps::kBoth && late)) {
        Keymaps::Map run = *m;
        s.pending.clear();
        s.has_exact = false;
        script_keys_ = !s.maps.empty();
        script_run_map(run);
        return true;
    }
    if ((r == Keymaps::kPrefix || r == Keymaps::kBoth) && !late) {
        if (r == Keymaps::kBoth) {
            s.exact = *m;
            s.has_exact = true;
            s.exact_len = keys.size();
        }
        s.pending_until = now_ns() + static_cast<u64>(std::max(0.0f, cfg_.key_timeout_ms)) * 1'000'000;
        return true;
    }
    // Not a mapping, and not the start of one.
    if (s.pending.size() == 1 && !s.has_exact && !late) {
        s.pending.clear();
        script_keys_ = !s.maps.empty();
        return false;
    }
    std::vector<ScriptUi::Pending> rest;
    if (s.has_exact) {  // the longest mapping they started with is what they were
        Keymaps::Map run = s.exact;
        rest.assign(s.pending.begin() + static_cast<std::ptrdiff_t>(s.exact_len), s.pending.end());
        s.pending.clear();
        s.has_exact = false;
        script_run_map(run);
    } else {  // the first key is itself, and the others are looked at afresh
        ScriptUi::Pending first = std::move(s.pending.front());
        rest.assign(std::make_move_iterator(s.pending.begin() + 1), std::make_move_iterator(s.pending.end()));
        s.pending.clear();
        script_replay(first);
    }
    for (ScriptUi::Pending& p : rest) {
        if (!script_ || !script_->L) break;
        const ScriptUi::Pending copy = p;
        if (!script_take(std::move(p))) script_replay(copy);
    }
    if (script_) script_keys_ = !script_->maps.empty() || !script_->pending.empty();
    return true;
}

// A key that was held back goes on as it would have.
void App::script_replay(const ScriptUi::Pending& p) {
    ++script_->unmapped;
    if (p.down) {
        on_key(p.ev);
        if (!p.text.empty()) typed_text(p.text.c_str());
    } else {
        typed_text(p.text.c_str());
    }
    if (script_) --script_->unmapped;
}

void App::script_run_map(const Keymaps::Map& m) {
    ScriptUi& s = *script_;
    if (m.fn >= 0) {
        s.count = cfg_.modal ? vim_->count() : 0;
        if (cfg_.modal && s.count && !vim_->pending()) vim_->cancel();
        lua_rawgeti(s.L, LUA_REGISTRYINDEX, m.fn);
        script_call(0, 0, ("mapping " + key_notation(m.lhs)).c_str());
        if (script_) script_->count = 0;
        pane_->cache_rev = ~0ull;
        dirty_ = true;
        return;
    }
    std::string err;
    if (!script_feed(m.keys, m.remap, &err)) notify("mapping " + key_notation(m.lhs) + ": " + err, kError);
}

// Keys in Vim's notation, as if typed: through the mappings or not.
bool App::script_feed(std::string_view notation, bool remap, std::string* err) {
    if (!script_) return false;
    std::vector<MapKey> keys;
    if (!parse_keys(notation, cfg_.key_leader, &keys, err)) return false;
    ScriptUi& s = *script_;
    if (s.feeding > 20) {
        *err = "mappings that type mappings, more than 20 deep";
        return false;
    }
    ++s.feeding;
    if (!remap) ++s.unmapped;
    for (const MapKey& k : keys) {
        if (k.kind == MapKey::kChar && !(k.mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd))) {
            std::string t;
            append_utf8(&t, k.ch);
            typed_text(t.c_str());
        } else {
            on_key(press_of(k));
        }
        if (!script_) return true;  // (a key that shut everything)
    }
    if (!remap) --s.unmapped;
    --s.feeding;
    return true;
}

// Typed text, wherever it goes: the finder box, the side panel, the mappings, the text.
void App::typed_text(const char* text) {
    ++typed_times_;
    if (script_drop_text_) {
        script_drop_text_ = false;
        return script_dropped(text);
    }
    if (plugins().context_text_take() || plugins().context_is({})) return;  // (a right click's menu took the key)
    if (leader().open() && leader().text(text)) return;  // the command menu, opened over anything (appleader.cpp)
    if (find_open_ && find_typed(text)) return;
    if (colours().text(text)) return;  // the colour picker (appcolour.cpp)
    if (note_tables().text(text)) return;  // a cell of the notes' table (appnotetable.cpp)
    if (cell_inputs().text(text)) return;  // the line a cell asks for (appcellinput.cpp)
    if (right_text(text)) return;  // the Outline, History or Messages has the keyboard (appright.cpp)
    if (leader().text(text)) return;  // the leader's menu, or its key opening it (appleader.cpp)
    if (panel_text(text)) return;
    if (start_text(text)) return;  // the start screen's keys (appstart.cpp)
    if (script_keys_ && script_text(text)) return;
    on_text(text);
}

// ---------------------------------------------------------------- events

void App::script_mask() {
    ScriptUi& s = *script_;
    const u32 had = s.mask;
    s.mask = s.trace ? ~0u >> (32 - kEvCount) : 0;  // (traced: every event is told of, whether something handles it or not)
    for (const ScriptUi::Handler& h : s.handlers) s.mask |= h.events;
    if ((s.mask & kWatched) && !(had & kWatched)) s.seen = false;  // looked at from now on
    script_modes_ = s.mask & (bit(kEvModeChanged) | bit(kEvInsertEnter) | bit(kEvInsertLeave));
    if (script_modes_ && !(had & (bit(kEvModeChanged) | bit(kEvInsertEnter) | bit(kEvInsertLeave)))) s.seen_mode = script_mode_char();
}

// Vim may have changed mode: every change is an event (in the order they
// came, at the next tick), however many keys one batch of input holds.
void App::script_mode_seen() {
    ScriptUi& s = *script_;
    const char mode = script_mode_char(), old = s.seen_mode;
    if (mode == old) return;
    s.seen_mode = mode;
    auto code = [](char m) { return m == 'b' ? std::string("\x16") : m == 'o' ? std::string("no") : std::string(1, m); };
    const u64 id = pane_->doc->id;
    script_event(kEvModeChanged, id, {}, code(old) + ":" + code(mode));
    const bool was = old == 'i' || old == 'R', is = mode == 'i' || mode == 'R';
    if (!was && is) script_event(kEvInsertEnter, id);
    if (was && !is) script_event(kEvInsertLeave, id);
}

std::string App::doc_language(const Doc& d) const {
    if (!d.lang.empty()) return d.lang == "-" ? std::string() : d.lang;  // (chosen from the status bar)
    if (d.ed.path.empty()) return {};
    char head[128];
    const u64 n = d.ed.buf.read(0, head, sizeof head);
    const std::string_view first(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
    return Syntax::language_for(d.ed.path, first, cfg_.grammars);
}

// An event for the next tick (it happened in the middle of something).
void App::script_event(u32 event, u64 doc, std::string file, std::string match) {
    if (!script_ || !(script_->mask & bit(event))) return;
    if (file.empty() && doc)
        if (Doc* d = find_doc(doc)) file = d->address();
    script_->queue.push_back({event, doc, std::move(file), std::move(match), {}});
}

void App::script_git_status(const std::string& root, const std::string& branch) { script_event(kEvGitStatus, 0, root, branch); }

// blit.lsp.request's answers: each given to its function, as Lua's (nil and
// why, when the server said it failed).
void App::script_lsp_answers() {
    if (script_waits()) return;  // (script_jobs asks again once the scripts go on)
    std::vector<Lsp::RawAnswer> got = lsp_->take_raw();
    for (Lsp::RawAnswer& r : got) {
        if (!script_ || !script_->L) return;
        ScriptUi& s = *script_;
        const auto it = s.lsp_asks.find(r.tag);
        if (it == s.lsp_asks.end()) continue;  // (its plugin has gone)
        const int fn = it->second.fn;
        s.lsp_asks.erase(it);
        lua_State* L = s.L;
        lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
        luaL_unref(L, LUA_REGISTRYINDEX, fn);
        if (r.failed) {
            lua_pushnil(L);
            lua_pushlstring(L, r.text.data(), r.text.size());
        } else {
            push_json_text(L, std::move(r.text));
            lua_pushnil(L);
        }
        script_call(2, 0, "blit.lsp.request");
    }
}

// The handlers of an event, now. `data`: a stack slot with something for them, or 0.
void App::script_fire(u32 event, u64 doc, const std::string& file, const std::string& match, int data) {
    if (!script_ || !script_->L || !(script_->mask & bit(event))) return;
    if (script_waits()) {  // (told of once the scripts go on)
        if (!data) script_->queue.push_back({event, doc, file, match, {}});
        return;
    }
    ScriptUi& s = *script_;
    const std::string& against = matched_by_name(event) ? match : file;
    // (Its functions, in the trace, are of this event; until the return, whichever it is.)
    struct Traced {
        std::weak_ptr<ScriptUi> ui;
        const ScriptTrace* trace;
        ~Traced() {
            if (const std::shared_ptr<ScriptUi> s = ui.lock(); s && s->trace && s->trace == trace) s->trace->end();
        }
    };
    const Traced traced{script_, s.trace};
    if (s.trace) s.trace->begin(kEventNames[event], matched_by_name(event) ? against : base_name(against), wall_ms(), doc);
    std::vector<u64> ids;
    for (const ScriptUi::Handler& h : s.handlers)
        if ((h.events & bit(event)) && pattern_matches(h.pattern, against)) ids.push_back(h.id);
    lua_State* L = s.L;
    if (data) data = lua_absindex(L, data);
    for (const u64 id : ids) {
        if (!script_ || script_->L != L) return;  // (a handler started everything afresh)
        auto it = std::find_if(s.handlers.begin(), s.handlers.end(), [&](const ScriptUi::Handler& h) { return h.id == id; });
        if (it == s.handlers.end()) continue;  // (an earlier one took it away)
        const int fn = it->fn;
        lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
        if (it->once) {
            s.handlers.erase(it);
            script_mask();
            luaL_unref(L, LUA_REGISTRYINDEX, fn);  // (the function is on the stack: it lives while it is called)
        }
        lua_createtable(L, 0, 6);
        lua_pushstring(L, kEventNames[event]);
        lua_setfield(L, -2, "event");
        lua_pushinteger(L, static_cast<lua_Integer>(doc));
        lua_setfield(L, -2, "buf");
        lua_pushlstring(L, file.data(), file.size());
        lua_setfield(L, -2, "file");
        lua_pushlstring(L, match.data(), match.size());
        lua_setfield(L, -2, "match");
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        lua_setfield(L, -2, "id");
        if (data) {
            lua_pushvalue(L, data);
            lua_setfield(L, -2, "data");
        }
        // (On the way of typing, a shorter time: a handler that takes a
        // second at each key is stopped before typing waits on it.)
        const bool typing = event == kEvTextChanged || event == kEvTextChangedI || event == kEvCursorMoved || event == kEvCursorMovedI;
        const bool ok = script_call(1, 0, kEventNames[event], typing ? cfg_.script_input_timeout_ms : 0);
        if (!script_ || script_->L != L) return;
        it = std::find_if(s.handlers.begin(), s.handlers.end(), [&](const ScriptUi::Handler& h) { return h.id == id; });
        if (it == s.handlers.end()) continue;
        if (script_strike(ok, it->fails, it->owner, std::string("its ") + kEventNames[event] + " handler")) {
            it = std::find_if(s.handlers.begin(), s.handlers.end(), [&](const ScriptUi::Handler& h) { return h.id == id; });
            if (it != s.handlers.end()) {
                luaL_unref(L, LUA_REGISTRYINDEX, it->fn);
                s.handlers.erase(it);
                script_mask();
            }
        }
    }
}

// Before and after a document is written (now: a handler may change it
// first). False if it has gone meanwhile.
bool App::script_write(bool after, u64 doc) {
    if (!script_ || !script_->L) return true;
    const u32 ev = after ? kEvBufWritePost : kEvBufWritePre;
    const bool piped = !after && std::ranges::any_of(script_->pipe_steps, [](const ScriptUi::PipeStep& p) { return p.pipe == "save"; });
    if ((!(script_->mask & bit(ev)) && !piped) || script_->writing == doc) return true;
    if (script_waits()) {  // (saved as it is: what would change it before cannot run)
        const bool any = std::ranges::any_of(script_->handlers, [&](const ScriptUi::Handler& h) { return h.events & bit(ev); });
        if (after) script_fire(ev, doc, find_doc(doc) ? find_doc(doc)->ed.path : std::string(), {});
        else if (any || piped) script_refused("What scripts do before a save");
        return true;
    }
    Doc* d = find_doc(doc);
    if (!d) return false;
    const std::string path = d->address();
    const u64 was = script_->writing;
    script_->writing = doc;
    script_fire(ev, doc, path, path);
    // The text through the "save" pipe, and what it gave put in its place, a step of its undo.
    if (Doc* now = piped ? find_doc(doc) : nullptr; now && now->has_own_text() && !now->read_only) {
        const std::string text = now->ed.buf.text(0, now->ed.buf.size());
        std::string out = text;
        script_pipe("save", *now, &out);
        if (now = find_doc(doc); now && out != text) script_put(*now, 0, now->ed.buf.size(), out);
    }
    if (script_) script_->writing = was;
    return find_doc(doc) != nullptr;
}

void App::script_opened(u64 doc, bool fresh) {
    if (!script_) return;
    Doc* d = find_doc(doc);
    if (!d) return;
    script_event(fresh ? kEvBufNewFile : kEvBufReadPost, doc, d->address(), d->address());
    script_event(kEvFileType, doc, d->address(), doc_language(*d));
}

void App::script_filetype(u64 doc) {
    if (const Doc* d = script_ ? find_doc(doc) : nullptr) script_event(kEvFileType, doc, d->address(), doc_language(*d));
}

void App::script_closed(Doc& d) {
    if (!script_) return;
    script_marks().closed(d);
    script_docs().closed(d.id);
    script_->marks.erase(d.id);
    ++script_->marks_gen;
    for (int gone : script_->maps.clear_buf(d.id)) script_->unref(gone);
    std::erase_if(script_->docs, [&](const auto& x) { return x.first == d.id; });
    script_event(kEvBufDelete, d.id, d.address(), d.address());
}

// A task of the Build tab's started, or ended (appbuild.cpp): BuildStart and
// BuildDone at the next tick, matched by the task's name, with what it is
// (and how it went) as their data.
void App::script_build_event(bool done, const std::string& name, const std::string& kind, const std::string& command, int status, u32 errors, u32 warnings,
                             bool stopped, double seconds) {
    if (done && errors + warnings > 0) qf_from_problems();  // (the build's problems: the quickfix list, for ]q and :cnext)
    const u32 ev = done ? kEvBuildDone : kEvBuildStart;
    if (!done && script_) script_->build_begun = name, ++script_->builds_begun;
    if (!script_ || !(script_->mask & bit(ev))) return;
    using Field = ScriptUi::Queued::Field;
    ScriptUi::Queued q{ev, pane_->doc->id, pane_->doc->ed.path, name, {}};
    q.data = {Field{"name", name, 0, 's'}, Field{"kind", kind, 0, 's'}, Field{"command", command, 0, 's'}};
    if (done) {
        q.data.push_back(Field{"status", {}, static_cast<double>(status), 'n'});
        q.data.push_back(Field{"errors", {}, static_cast<double>(errors), 'n'});
        q.data.push_back(Field{"warnings", {}, static_cast<double>(warnings), 'n'});
        q.data.push_back(Field{"stopped", {}, stopped ? 1.0 : 0.0, 'b'});
        q.data.push_back(Field{"seconds", {}, seconds, 'f'});
    }
    script_->queue.push_back(std::move(q));
}

// A User event of blit's own (ShareJoined, ShareLeft, ShareEnded: appshare.cpp),
// its data a name (who, or why it ended).
void App::script_user_event(const std::string& pattern, const std::string& name) {
    if (!script_ || !(script_->mask & bit(kEvUser))) return;
    using Field = ScriptUi::Queued::Field;
    ScriptUi::Queued q{kEvUser, pane_->doc->id, pane_->doc->ed.path, pattern, {}};
    q.data = {Field{"name", name, 0, 's'}};
    script_->queue.push_back(std::move(q));
}

void App::script_focus(bool gained) {
    if (gained) overrides_check();  // (overrides.conf changed in another program: read again)
    if (!script_ || !script_->L) {
        if (gained && fs_kind(init_path_)) script_restart();  // (an init.lua made since blit started)
        return;
    }
    if (gained && script_->L && file_stamp(script_->init_path) != script_->init_stamp) {
        script_restart();
        return;
    }
    if (gained && plugins().plugin_check_disk()) return;  // (a plugin's file changed elsewhere: that plugin again)
    if (gained) ScriptApi::setups_disk(*this);            // (a project's or a machine's: that one)
    script_event(gained ? kEvFocusGained : kEvFocusLost, pane_->doc->id);
}

bool App::script_runs(const std::string& path) {
    const std::string full = full_path(path);
    if (full.find("/.blit/") != std::string::npos || full == full_path(overrides_path())) return true;
    if (!full.ends_with(".lua")) return false;
    return full.starts_with(full_path(parent_of(init_path_)) + "/") || (script_ && (path == script_->init_path || (script_->L && !plugins().plugin_of_path(path).empty())));
}

void App::script_saved(const std::string& path) {
    // A trusted folder's script (.blit/init.lua, local.lua, env) saved here:
    // the user's own change, that one trusted as it is now (not asked about
    // as a pulled one is).
    const std::string full = full_path(path);
    if (const size_t at = full.rfind("/.blit/"); at != std::string::npos && folder_trusted(full.substr(0, at))) {
        const std::string dir = full.substr(0, at), rel = full.substr(at + 1);
        if (const FolderScripts now = folder_scripts(dir); now.contains(rel)) folder_scripts_approve(dir, {{rel, now.at(rel)}});
    }
    // A plugin's file: that plugin alone again, everything it made gone first.
    if (path.ends_with(".lua") && script_ && script_->L)
        if (const std::string name = plugins().plugin_of_path(path); !name.empty()) {
            plugins().plugin_reload(name);
            return keys_changed();
        }
    // A project's file, or a machine's: that one again.
    if (ScriptApi::setups_saved(*this, full)) return keys_changed();
    // overrides.conf saved here: read again (no script runs for it).
    if (full_path(path) == full_path(overrides_path())) {
        overrides_check();
        return;
    }
    // A script of the settings' was saved: all of them run again.
    const std::string dir = parent_of(init_path_) + "/";
    const bool ours = path.ends_with(".lua") && (path.starts_with(dir) || (script_ && path == script_->init_path));
    if (!ours) return;
    if (!script_) script_ = std::make_shared<ScriptUi>();
    script_->announce = true;
    script_restart();
    keys_changed();
}

// What the commands outside Vim's own do: :lua, :=, :set, :map, a script's.
void App::script_ex(const VimRequest& q) {
    const std::string& name = q.name;
    auto is = [&](std::initializer_list<const char*> names) {
        for (const char* n : names)
            if (name == n) return true;
        return false;
    };
    if (name == "=" || is({"lua"})) {
        std::string code = q.arg;
        if (code.empty() && q.ranged) {  // :'<,'>lua runs the lines
            const Editor& ed = pane_->doc->ed;
            const u64 a = ed.buf.line_start(q.line0), b = q.line1 + 1 < ed.buf.line_count() ? ed.buf.line_start(q.line1 + 1) : ed.buf.size();
            code = ed.buf.text(a, b - a);
            if (!script_ensure()) return;
            script_string(code, "=(:lua)");
            return;
        }
        if (name == "lua" && !code.starts_with("=")) {
            if (!script_ensure()) return;
            script_string(code, "=(:lua)");
            return;
        }
        if (code.starts_with("=")) code.erase(0, 1);
        if (!script_ensure() || !script_api("_eval")) return;
        lua_pushlstring(script_->L, code.data(), code.size());
        script_call(1, 0, ":lua");
        return;
    }
    if (is({"luafile", "so", "source"})) {
        std::string path = q.arg.empty() || q.arg == "%" ? pane_->doc->ed.path : q.arg;
        path = from_tilde(path);
        if (!path.empty() && path[0] != '/') {
            const std::string* root = panel_root();
            path = (root ? *root : default_workdir()) + "/" + path;
        }
        if (script_ && path == script_->init_path) return script_restart();
        if (!path.ends_with(".lua")) {
            vim_->say("E484: Only Lua files can be sourced: " + path);
            return;
        }
        script_file(path);
        return;
    }
    if (is({"mes", "messages"})) return messages_show();
    if (is({"h", "help"})) return updates().manual_help(q.arg);  // (blit's own manual)
    if (is({"se", "set"})) return script_set_command(q.arg);
    if (is({"setl", "setlocal"})) return script_set_command(q.arg, true);
    const bool is_map = [&] {
        std::string_view rest = name;
        if (rest != "map" && rest != "noremap" && rest != "unmap" && !rest.empty() && std::strchr("nivxoc", rest[0])) rest.remove_prefix(1);
        return rest == "map" || rest == "noremap" || rest == "unmap";
    }();
    if (is_map) {
        // :map, :nnoremap and the like: lhs rhs (and with nothing, the mappings there are).
        if (!script_ensure()) return;
        ScriptUi& s = *script_;
        const bool un = name.find("unmap") != std::string::npos;
        const bool noremap = name.find("noremap") != std::string::npos;
        const char first = name[0];
        const std::string modes = std::strchr("nivxoc", first) && name.size() > 1 && name[1] != 'o' ? std::string(1, first) : std::string();
        std::string_view arg = q.arg;
        const size_t space = arg.find(' ');
        const std::string lhs(arg.substr(0, space));
        std::string rhs = space == std::string_view::npos ? std::string() : std::string(arg.substr(space + 1));
        while (!rhs.empty() && rhs.front() == ' ') rhs.erase(0, 1);
        if (lhs.empty()) {
            ScriptUi::Float f;
            f.id = s.next_float++;
            for (const Keymaps::Map& m : s.maps.all()) {
                std::string line;
                for (const auto& [b, letter] : {std::pair{Keymaps::kNormal, 'n'}, {Keymaps::kInsert, 'i'}, {Keymaps::kVisual, 'v'}, {Keymaps::kPending, 'o'}, {Keymaps::kCommand, 'c'}})
                    line += m.modes & b ? letter : ' ';
                line += "  " + key_notation(m.lhs);
                line.resize(std::max<size_t>(line.size() + 2, 22), ' ');
                line += m.fn >= 0 ? (m.desc.empty() ? std::string("<function>") : m.desc) : m.keys + (m.desc.empty() ? "" : "  " + m.desc);
                f.lines.push_back(std::move(line));
            }
            if (f.lines.empty()) f.lines.push_back("No mappings");
            f.title = "Mappings";
            f.at = kAtCenter;
            f.doc = pane_->doc->id;
            s.floats.push_back(std::move(f));
            dirty_ = true;
            return;
        }
        const u8 mode_bits = Keymaps::modes_of(modes);
        std::string err;
        std::vector<MapKey> keys;
        if (!parse_keys(lhs, cfg_.key_leader, &keys, &err)) {
            vim_->say("E474: " + err);
            return;
        }
        const Keymaps::Who by = s.depth > 0 ? ScriptApi::map_who(s.L) : s.map_who(s.session() ? ScriptUi::kSession : "");
        if (un) {
            for (int gone : s.maps.remove(mode_bits, keys, 0, {}, &by)) s.unref(gone);
        } else {
            if (rhs.empty()) {
                vim_->say("E474: what the keys do is missing");
                return;
            }
            Keymaps::Map m;
            m.lhs = std::move(keys);
            m.modes = mode_bits;
            m.keys = rhs;
            m.remap = !noremap;
            m.owner = by.owner;
            for (int gone : s.maps.set(std::move(m), &by)) s.unref(gone);
        }
        script_keys_ = !s.maps.empty() || !s.pending.empty();
        return;
    }
    if (is({"command", "com"})) {
        // :command Name what-it-does (a command line; <args> is what follows the name).
        std::string_view arg = q.arg;
        const size_t space = arg.find(' ');
        const std::string cname(arg.substr(0, space));
        const std::string ex = space == std::string_view::npos ? std::string() : std::string(arg.substr(space + 1));
        if (cname.empty() || !std::isupper(static_cast<u8>(cname[0])) || ex.empty()) {
            vim_->say("E183: :command Name what-it-does (the name starts with a capital)");
            return;
        }
        if (!script_ensure()) return;
        ScriptUi& s = *script_;
        setups::put(s.commands, s.depth > 0 ? ScriptApi::who(s.L) : s.who(s.session() ? ScriptUi::kSession : ""), ScriptUi::Command{cname, ex, {}, "*", LUA_NOREF, false, false, {}});
        return;
    }
    if (is({"delcommand", "delc"})) {
        if (!script_) return;
        ScriptUi& s = *script_;
        if (setups::take_out(s.commands, s.depth > 0 ? ScriptApi::who(s.L) : s.who(s.session() ? ScriptUi::kSession : ""), [&](const ScriptUi::Command& c) { return c.name == q.arg; }, true)) return;
        vim_->say("E184: No such user-defined command: " + q.arg);
        return;
    }
    // A script's command. (blit's own plugin commands make a Lua state when there is none: :PlugLoad a folder.)
    if (name.starts_with("Plug") && (!script_ || !script_->L) && !script_ensure()) return;
    if (!script_ || !script_->L) {
        vim_->say("E492: Not an editor command: " + name);
        return;
    }
    ScriptUi& s = *script_;
    const ScriptUi::Command* c = nullptr;
    for (const ScriptUi::Command& have : s.commands)
        if (have.name == name) c = &have;
    if (!c) {
        vim_->say("E492: Not an editor command: " + name);
        return;
    }
    if (q.force && !c->bang) {
        vim_->say("E477: No ! allowed");
        return;
    }
    if (q.ranged && !c->range) {
        vim_->say("E481: No range allowed");
        return;
    }
    const std::vector<std::string> fargs = [&] {
        std::vector<std::string> out;
        std::string word;
        for (const char ch : q.arg) {
            if (ch == ' ') {
                if (!word.empty()) out.push_back(std::move(word)), word.clear();
            } else {
                word += ch;
            }
        }
        if (!word.empty()) out.push_back(std::move(word));
        return out;
    }();
    const std::string& n = c->nargs;
    if ((n == "0" && !fargs.empty()) || (n == "1" && q.arg.empty()) || (n == "+" && fargs.empty()) || (n == "?" && fargs.size() > 1)) {
        vim_->say("E471: " + name + (n == "0" ? " takes no arguments" : n == "1" || n == "+" ? " needs an argument" : " takes one argument at most"));
        return;
    }
    if (c->native) {
        const auto run = c->native;
        run(q.arg);
        vim_after(Vim::kHandled);
        return;
    }
    if (c->fn == LUA_NOREF) {
        std::string ex = c->ex;
        for (size_t at = 0; (at = ex.find("<args>", at)) != std::string::npos; at += q.arg.size()) ex.replace(at, 6, q.arg);
        if (s.expanding > 20) {
            vim_->say("E169: Command too recursive: " + name);
            return;
        }
        ++s.expanding;  // (what the command runs is carried out in vim_after: the count covers both)
        vim_->ex(pane_->doc->ed, ex);
        vim_after(Vim::kHandled);
        if (script_) --script_->expanding;
        return;
    }
    lua_State* L = s.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, c->fn);
    lua_createtable(L, 0, 7);
    lua_pushlstring(L, q.arg.data(), q.arg.size());
    lua_setfield(L, -2, "args");
    lua_createtable(L, static_cast<int>(fargs.size()), 0);
    for (size_t i = 0; i < fargs.size(); ++i) {
        lua_pushlstring(L, fargs[i].data(), fargs[i].size());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    lua_setfield(L, -2, "fargs");
    lua_pushboolean(L, q.force);
    lua_setfield(L, -2, "bang");
    lua_pushinteger(L, q.ranged ? 2 : 0);
    lua_setfield(L, -2, "range");
    lua_pushinteger(L, static_cast<lua_Integer>(q.line0 + 1));
    lua_setfield(L, -2, "line1");
    lua_pushinteger(L, static_cast<lua_Integer>(q.line1 + 1));
    lua_setfield(L, -2, "line2");
    lua_pushlstring(L, name.data(), name.size());
    lua_setfield(L, -2, "name");
    script_call(1, 0, (":" + name).c_str());
}

namespace {

// A setting's name as :set takes it: the settings file's ("editor.tab_width"),
// the part after the last dot alone where that is enough ("tab_width"), or
// one of Vim's ("ts"). The whole key; "" if there is none; "?" and the keys
// it could be if it is not enough.
std::string set_key(const std::string& n) {
    for (const auto& v : kVimNames)
        if (n == v.vim) return v.key;
    std::string found;
    for (const char* k : config_keys()) {
        const std::string_view key = k;
        if (key == n) return std::string(key);
        const size_t dot = key.rfind('.');
        if (key.substr(dot + 1) == n) {
            if (!found.empty()) return "?" + found + " " + std::string(key);
            found = key;
        }
    }
    return found;
}

// A key as :set is best told it: the part after the last dot, where that is enough.
std::string set_short(std::string_view key) {
    const std::string tail(key.substr(key.rfind('.') + 1));
    return set_key(tail) == key ? tail : std::string(key);
}

bool starts_nocase(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<u8>(s[i])) != std::tolower(static_cast<u8>(prefix[i]))) return false;
    return true;
}

}  // namespace

// Tab on a ":set" command line: the name being typed completed, then
// (after "=") its value: true or false for a switch, a theme's name for
// the themes, what it is now for the rest. Tab again goes on to the next
// that fits, Shift+Tab back. False: not a ":set" line.
bool App::set_complete(int by) {
    const std::string line = vim_->status();  // ":" and what is typed
    const size_t space = line.find(' ');
    if (line.size() < 2 || line[0] != ':' || space == std::string::npos) return false;
    const std::string command = line.substr(1, space - 1);
    if (command != "se" && command != "set" && command != "setl" && command != "setlocal") return false;
    if (!script_) script_ = std::make_shared<ScriptUi>();
    ScriptUi& s = *script_;
    if (line != s.set_made || s.set_options.empty()) {
        // What to choose among, for the word at the end.
        const size_t start = line.rfind(' ') + 1;
        const std::string word = line.substr(start);
        s.set_head = line.substr(1, start - 1);
        s.set_options.clear();
        if (const size_t eq = word.find_first_of("=:"); eq != std::string::npos) {
            const std::string name = word.substr(0, eq), typed = word.substr(eq + 1);
            const std::string key = set_key(name);
            if (key.empty() || key[0] == '?') return true;
            std::vector<std::string> values;
            const ConfigValue now = config_get(cfg_, key);
            if (now.kind == ConfigValue::kBool) {
                values = {"true", "false"};
            } else if (key == "theme.dark" || key == "theme.light") {
                for (const auto& [theme, colours] : cfg_.themes) values.push_back(theme);
            } else if (now.kind == ConfigValue::kNumber) {
                char buf[48];
                std::snprintf(buf, sizeof buf, "%g", now.number);
                values.push_back(buf);
            } else if (now.kind == ConfigValue::kText) {
                values.push_back(now.text.find(' ') == std::string::npos ? now.text : toml_quote(now.text));
            } else if (now.kind == ConfigValue::kList) {
                std::string all;
                for (const std::string& v : now.list) all += (all.empty() ? "" : ",") + v;
                values.push_back(all);
            }
            for (const std::string& v : values)
                if (starts_nocase(v, typed)) s.set_options.push_back(word.substr(0, eq + 1) + v);
        } else {
            // A name: the settings', the short way where that is enough;
            // "no" before a switch's.
            const bool no = word.starts_with("no");
            for (const char* k : config_keys()) {
                const std::string name = set_short(k);
                const bool flag = config_get(cfg_, k).kind == ConfigValue::kBool;
                if (starts_nocase(name, word) || starts_nocase(k, word)) s.set_options.push_back(starts_nocase(name, word) ? name : k);
                else if (no && flag && starts_nocase(name, word.substr(2))) s.set_options.push_back("no" + name);
            }
            std::sort(s.set_options.begin(), s.set_options.end());
            s.set_options.erase(std::unique(s.set_options.begin(), s.set_options.end()), s.set_options.end());
        }
        if (s.set_options.empty()) return true;  // (nothing fits: the Tab is no use to the line either)
        s.set_at = by > 0 ? 0 : s.set_options.size() - 1;
    } else {
        const size_t n = s.set_options.size();
        s.set_at = (s.set_at + n + (by > 0 ? 1 : n - 1)) % n;
    }
    const std::string text = s.set_head + s.set_options[s.set_at];
    vim_->open_command(pane_->doc->ed, ':', text, false);
    s.set_made = ":" + text;
    dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- choosing a theme

// Every theme in a list, the one in use chosen. Each is put on as the
// choice comes to it; Esc puts the one there was back, Enter writes the one
// chosen into overrides.conf (settings_write), for the system's appearance
// as it is now, or for the slot asked for (a theme row of the settings
// screen): then blit is shown as in that mode until the list goes.
void App::theme_choose(int slot) {
    const bool dark = slot < 0 ? App::dark() : slot == 1;
    const std::string was = dark ? cfg_.theme_dark : cfg_.theme_light;
    std::vector<std::string> names;
    size_t at = 0;
    for (const auto& [name, colours] : cfg_.themes) {
        if (name == was || (!cfg_.themes.contains(was) && name == (dark ? "blit-dark" : "blit-light"))) at = names.size();
        names.push_back(name);
    }
    auto put_on = [this, dark](const std::string& name) {
        (dark ? cfg_.theme_dark : cfg_.theme_light) = name;
        theme_slot_tried_ = dark;
        pick_theme();
    };
    auto put_back = [this, dark, was] {
        (dark ? cfg_.theme_dark : cfg_.theme_light) = was;
        theme_slot_tried_ = -1;
        pick_theme();
    };
    find_preview_item(dark ? "Theme in dark mode" : "Theme in light mode", names, at, [names, put_on](int i) { put_on(names[static_cast<size_t>(i)]); },
                      [this, names, dark, put_back](int i) {
                          put_back();  // (then made a setting: what it was is what goes back if that is not one)
                          if (i < 0) return;
                          const std::string& name = names[static_cast<size_t>(i)];
                          ConfigValue v;
                          v.kind = ConfigValue::kText;
                          v.text = name;
                          settings_write(dark ? "theme.dark" : "theme.light", &v);  // (into overrides.conf, as the settings screen's)
                      },
                      put_back);
    if (dark != App::dark()) put_on(was);  // (the other mode's own, from the start)
    // Each says whether it is light or dark (by its background), and the
    // one in use says so.
    std::vector<std::string> notes;
    for (const std::string& name : names) {
        const Rgb& bg = cfg_.themes.find(name)->second.background;
        const bool light = !is_dark(bg.r, bg.g, bg.b);
        notes.push_back(std::string(light ? "light" : "dark") + (name == names[at] ? " \xC2\xB7 in use" : ""));
    }
    find_notes(std::move(notes));
}

// :set name=value, :set name, :set noname, :set name? (the names are the
// settings file's, the part after the last dot alone where that is
// enough, or a few of Vim's).
void App::script_set_command(const std::string& arg, bool local) {
    if (arg.empty()) {
        vim_->say("Settings: :set name=value (font.size=14, tab_width=2, ligatures, noligatures)");
        return;
    }
    std::string said;
    size_t at = 0;
    while (at < arg.size()) {
        while (at < arg.size() && arg[at] == ' ') ++at;
        size_t end = at;
        bool quoted = false;
        while (end < arg.size() && (quoted || arg[end] != ' ')) {
            if (arg[end] == '"') quoted = !quoted;
            ++end;
        }
        std::string word = arg.substr(at, end - at);
        at = end;
        if (word.empty()) continue;
        const size_t eq = word.find_first_of("=:");
        std::string name = word.substr(0, eq);
        std::string value = eq == std::string::npos ? std::string() : word.substr(eq + 1);
        const bool ask = name.ends_with("?");
        if (ask) name.pop_back();
        // (Vim's filetype: the file's language, as the status bar chooses it.)
        if ((name == "ft" || name == "filetype") && pane_ && pane_->doc) {
            if (ask || eq == std::string::npos) {
                const std::string now = file_language();
                vim_->say("filetype=" + (now.empty() ? std::string("text") : now));
                return;
            }
            std::string lang = value == "text" || value == "none" ? std::string("-") : value;
            if (lang == "c++") lang = "cpp";
            if (lang != "-" && std::ranges::none_of(grammar_list(cfg_.grammars), [&](const GrammarSource& g) { return g.name == lang; })) {
                vim_->say("E474: No language called " + value);
                return;
            }
            set_language(*pane_->doc, lang);
            continue;
        }
        // (:setlocal of the indent: this file's own, as the status bar
        // chooses it; another setting is every file's, and said so.)
        if (local && pane_ && pane_->doc && !ask) {
            Doc& d = *pane_->doc;
            if ((name == "sw" || name == "shiftwidth" || name == "sts" || name == "softtabstop") && eq != std::string::npos) {
                const int n = std::atoi(value.c_str());
                if (n <= 0 || n > 16) return vim_->say("E487: Argument must be positive: " + word);
                d.indent_chosen = true, d.ec_indent = false, d.indent_tabs = false, d.indent_step = static_cast<u32>(n);
                vim_attach();
                continue;
            }
            if (name == "et" || name == "expandtab" || name == "noet" || name == "noexpandtab") {
                d.indent_chosen = true, d.ec_indent = false;
                d.indent_tabs = name.starts_with("no");
                if (!d.indent_tabs && !d.indent_step) d.indent_step = indent_step();
                vim_attach();
                continue;
            }
            said += (said.empty() ? "" : "; ") + name + " is every file's (:setlocal sets only sw and et)";
        }
        bool flag = true;
        std::string key = set_key(name);
        if (key.empty() && eq == std::string::npos && name.starts_with("no")) {
            key = set_key(name.substr(2));
            flag = false;
        }
        if (key.empty()) {
            vim_->say("E518: Unknown option: " + name);
            return;
        }
        if (key[0] == '?') {
            vim_->say("E518: Which one: " + key.substr(1));
            return;
        }
        const ConfigValue now = config_get(cfg_, key);
        if (ask || (eq == std::string::npos && now.kind != ConfigValue::kBool)) {
            std::string shown;
            switch (now.kind) {
                case ConfigValue::kBool: shown = now.flag ? "true" : "false"; break;
                case ConfigValue::kNumber: {
                    char buf[48];
                    std::snprintf(buf, sizeof buf, "%g", now.number);
                    shown = buf;
                    break;
                }
                case ConfigValue::kText: shown = toml_quote(now.text); break;
                default:
                    for (const std::string& s : now.list) shown += (shown.empty() ? "" : ",") + s;
                    break;
            }
            said += (said.empty() ? "" : "  ") + key + "=" + shown;
            if (const std::string from = setting_from(key); !from.empty() && !from.starts_with(":") && ask) said += " (set in " + from + ")";  // (:set key? says which file set it; one :set set needs no saying)
            continue;
        }
        std::string toml;
        if (now.kind == ConfigValue::kBool) {
            toml = eq == std::string::npos ? (flag ? "true" : "false") : value;
        } else if (now.kind == ConfigValue::kNumber) {
            toml = value;
        } else if (now.kind == ConfigValue::kText) {
            toml = value.size() >= 2 && value.front() == '"' && value.back() == '"' ? value : toml_quote(value);
        } else {
            toml = "[";
            for (size_t from = 0; from <= value.size() && !value.empty();) {
                const size_t comma = std::min(value.find(',', from), value.size());
                toml += (toml.size() > 1 ? ", " : "") + toml_quote(value.substr(from, comma - from));
                from = comma + 1;
            }
            toml += "]";
        }
        const std::string wrong = script_set(key, toml, ":set");
        if (!wrong.empty()) {
            vim_->say("E474: " + wrong.substr(0, wrong.find('\n')));
            return;
        }
    }
    if (!said.empty()) vim_->say(said);
}

// The finder box a script asked for has an answer: an item (by its
// place, from 0), what was typed (blit.ui.input), or nothing.
void App::script_chose(bool chosen, int index, const std::string& typed) {
    if (!script_ || !script_->L || script_->pick_fn == LUA_NOREF) return;
    ScriptUi& s = *script_;
    lua_State* L = s.L;
    const int fn = s.pick_fn, items = s.pick_items;
    s.pick_fn = s.pick_items = LUA_NOREF;
    s.pick_unref();
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
    luaL_unref(L, LUA_REGISTRYINDEX, fn);
    if (!chosen) {
        lua_pushnil(L);
        lua_pushnil(L);
    } else if (items == LUA_NOREF) {
        lua_pushlstring(L, typed.data(), typed.size());
        lua_pushnil(L);
    } else {
        lua_rawgeti(L, LUA_REGISTRYINDEX, items);
        lua_rawgeti(L, -1, index + 1);
        lua_remove(L, -2);
        lua_pushinteger(L, index + 1);
    }
    if (items != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, items);
    script_call(2, 0, items == LUA_NOREF ? "blit.ui.input" : "blit.ui.select");
}

// ---------------------------------------------------------------- hardware for scripts

// A script (anything run inside script_call, or what one queued before the
// window was up) may write to boards and instruments only while the user
// has armed hardware for scripts: a plugin that flashes, resets or sends to
// a bus by mistake, or one that should not, cannot without the user's say.
bool App::hardware_armed(const std::string& what) {
    const bool scripted = script_ && (script_->depth > 0 || script_->replaying);
    command_is_careful();
    if (!scripted || hw_gate_->open()) return true;
    const int minutes = cfg_.script_hardware_arm_minutes;
    const AskedScope asked(user_asked_, true);  // (it waits for the user: shown while presenting too)
    notify_act("A script tried to " + what + ": hardware is not armed for scripts", kWarn, "Arm for " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes"),
               [this] { hardware_arm(true); });
    return false;
}

std::shared_ptr<const HwGate> App::hardware_gate_here() {
    if (script_ && (script_->depth > 0 || script_->replaying)) return hw_gate_;
    static const std::shared_ptr<const HwGate> kOpen = [] {
        auto g = std::make_shared<HwGate>();
        g->arm(~u64{0});
        return g;
    }();
    return kOpen;
}

// "Arm hardware for scripts" and "Disarm hardware for scripts". Never by a
// script: only the user arms it (their command, or the button on the message).
void App::hardware_arm(bool on) {
    if (on && script_ && (script_->depth > 0 || script_->replaying)) return notify("A script tried to arm hardware for scripts: only you can, with Arm hardware for scripts", kWarn);
    if (!on) {
        if (!hw_gate_->until()) return notify("Hardware is not armed for scripts");
        hw_gate_->disarm();
        keep_message("Hardware disarmed for scripts");
        notify("Hardware disarmed for scripts");
        dirty_ = true;
        return;
    }
    const int minutes = cfg_.script_hardware_arm_minutes;
    hw_gate_->arm(now_ns() + static_cast<u64>(minutes) * 60'000'000'000ull);
    const std::string said = "Hardware armed for scripts for " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes") + ": they may flash, reset and write to boards and instruments";
    keep_message(said);
    notify(said);
    dirty_ = true;
}

// Its word on the bottom line while armed: the minutes left.
std::string App::hardware_word() const {
    const u64 now = now_ns(), until = hw_gate_->until();
    if (until <= now) return {};
    const u64 left = (until - now + 59'999'999'999ull) / 60'000'000'000ull;
    return "hardware armed " + std::to_string(left) + " min";
}

// When the word changes (the next minute), or it lapses.
int App::hardware_wait_ms() const {
    const u64 now = now_ns(), until = hw_gate_->until();
    if (until <= now) return until ? 0 : -1;
    const u64 next = (until - now) % 60'000'000'000ull;
    return static_cast<int>((next ? next : 60'000'000'000ull) / 1'000'000 + 1);
}

void App::hardware_tick() {
    const u64 now = now_ns(), until = hw_gate_->until();
    if (!until) return;
    if (now >= until) {
        hw_gate_->disarm();
        keep_message("Hardware for scripts is disarmed again: its time ran out (Arm hardware for scripts arms it)");
        notify("Hardware for scripts is disarmed again: its time ran out");
        dirty_ = true;
        return;
    }
    const u64 minute = (until - now) / 60'000'000'000ull;
    if (minute != hw_minute_shown_) hw_minute_shown_ = minute, dirty_ = true;
}

// ---------------------------------------------------------------- the loop

// Timers that are due, mapping keys that waited too long, events, boxes
// that are to go, a fresh start that was asked for.
void App::script_tick() {
    ScriptUi& s = *script_;
    if (s.held) {  // (one is stopped: the rest wait for it; mappings to other keys and the messages go on)
        if (!s.pending.empty() && now_ns() >= s.pending_until) script_match(true);
        if (s.jobs && s.jobs->waiting()) script_jobs();
        return script_expire();
    }
    if (s.reload && s.depth == 0) {
        script_restart();
        return;
    }
    if (s.depth == 0 && (!s.reload_wanted.empty() || !s.unload_wanted.empty())) {
        plugins().plugin_pending();
        if (!script_ || !script_->L) return;
    }
    if (ScriptApi::setups_waiting(s)) {
        ScriptApi::setups_tick(*this);
        if (!script_ || !script_->L) return;
    }
    if (!s.L) {
        // (Only messages: their boxes go when their time is up.)
        script_docs().tick();  // (a session's documents of scripts there are none of: they say so)
        script_expire();
        return;
    }
    // (The clock is read only when something here keeps time: this runs after every key.)
    if (!s.pending.empty() && now_ns() >= s.pending_until) script_match(true);
    if (!script_ || !script_->L) return;
    // What programs have said, also when the wake for it was not heard
    // (the scripts not ready for it then): told once for a run of events,
    // one missed would have kept every later one waiting, for good.
    if (!s.backlog.empty() || (s.jobs && s.jobs->waiting()) || s.there_said) script_jobs();
    script_lives();
    if (!script_ || !script_->L) return;
    script_timers();
    if (!script_ || !script_->L) return;
    script_marks().tick();  // (the marks of the lines on show: asked for, and put in place)
    script_docs().tick();   // (the scripts' documents: loaded, saved)
    if (!script_ || !script_->L) return;
    script_tick_queue();
    if (!script_ || !script_->L) return;
    if (!script_->panels.empty() && script_->depth == 0) plugins().script_panels_seen();  // (a panel shown or hidden by a click, a tab, a key)
    if (!script_ || !script_->L) return;
    script_preview();
    if (!script_ || !script_->L) return;
    script_watch();
    script_expire();
}

// Timers: each due one once, in the order they are due.
void App::script_timers() {
    if (!script_ || !script_->L || script_->timers.empty()) return;
    ScriptUi& s = *script_;
    const u64 now = now_ns();
    std::vector<std::pair<u64, u64>> when;
    for (const ScriptUi::Timer& t : s.timers)
        if (t.due <= now) when.push_back({t.due, t.id});
    std::sort(when.begin(), when.end());
    for (const auto& [at, id] : when) {
        if (!script_ || !script_->L) return;
        auto it = std::find_if(s.timers.begin(), s.timers.end(), [&](const ScriptUi::Timer& t) { return t.id == id; });
        if (it == s.timers.end()) continue;
        const int fn = it->fn;
        const bool every = it->every != 0;
        const std::string owner = it->owner;
        lua_rawgeti(s.L, LUA_REGISTRYINDEX, fn);
        if (every) {
            it->due += it->every;
            if (it->due <= now) it->due = now + it->every;  // (late: on from now, not all the missed ones at once)
        } else {
            s.timers.erase(it);
            luaL_unref(s.L, LUA_REGISTRYINDEX, fn);
        }
        const bool ok = script_call(0, 0, "timer");
        if (!every || !script_ || !script_->L) continue;
        // (A repeating one that keeps failing is stopped.)
        it = std::find_if(s.timers.begin(), s.timers.end(), [&](const ScriptUi::Timer& t) { return t.id == id; });
        if (it != s.timers.end() && script_strike(ok, it->fails, owner, "a repeating timer (blit.every)")) {
            it = std::find_if(s.timers.begin(), s.timers.end(), [&](const ScriptUi::Timer& t) { return t.id == id; });
            if (it != s.timers.end()) {
                luaL_unref(s.L, LUA_REGISTRYINDEX, it->fn);
                s.timers.erase(it);
            }
        }
    }
}

// What scripts watch and are connected to (blit.fs.watch, blit.tcp): the
// function of each that has news called, which asks what it is.
void App::script_lives() {
    if (!script_ || !script_->L || script_->lives.empty()) return;
    ScriptUi& s = *script_;
    std::vector<u64> ids;
    for (const ScriptUi::Live& l : s.lives)
        if (!l.stopped && l.it->news()) ids.push_back(l.id);
    const auto at = [&](u64 id) { return std::find_if(s.lives.begin(), s.lives.end(), [&](const ScriptUi::Live& l) { return l.id == id && !l.stopped; }); };
    for (const u64 id : ids) {
        auto it = at(id);
        if (it == s.lives.end()) continue;
        const std::string owner = it->owner;
        const char* what = it->what;
        const AskedScope asked(user_asked_, it->asked);
        lua_rawgeti(s.L, LUA_REGISTRYINDEX, it->fn);
        const bool ok = script_call(0, 0, what);
        if (!script_ || !script_->L) return;
        if (it = at(id); it != s.lives.end() && script_strike(ok, it->fails, owner, what))
            if (it = at(id); it != s.lives.end()) it->stopped = true;
        if (!script_ || !script_->L) return;
    }
    std::erase_if(s.lives, [&](ScriptUi::Live& l) {
        if (l.stopped) s.unref(l.fn);
        return l.stopped;
    });
}

// With no window (blit --lua): what the script's tasks wait for, until
// every one has ended.
void App::script_finish() {
    if (!env_settled_) {  // (nothing here sets blit's environment)
        env_settled_ = true;
        if (script_ && script_->jobs) script_->jobs->release();
    }
    while (script_ && script_->L && !script_->tasks.empty()) {
        script_jobs();
        script_lives();
        script_timers();
        script_tick_queue();
        SDL_Delay(1);
    }
}

// Events that came in the middle of something.
void App::script_tick_queue() {
    while (script_ && script_->L && !script_->queue.empty()) {
        std::vector<ScriptUi::Queued> q;
        q.swap(script_->queue);
        for (const ScriptUi::Queued& e : q) {
            if (!script_ || !script_->L) return;
            if (e.data.empty()) {
                script_fire(e.event, e.doc, e.file, e.match);
                continue;
            }
            lua_State* L = script_->L;
            lua_createtable(L, 0, static_cast<int>(e.data.size()));
            for (const ScriptUi::Queued::Field& f : e.data) {
                if (f.kind == 'n') lua_pushinteger(L, static_cast<lua_Integer>(f.num));
                else if (f.kind == 'f') lua_pushnumber(L, f.num);
                else if (f.kind == 'b') lua_pushboolean(L, f.num != 0);
                else lua_pushlstring(L, f.text.data(), f.text.size());
                lua_setfield(L, -2, f.key.c_str());
            }
            script_fire(e.event, e.doc, e.file, e.match, -1);
            if (script_ && script_->L == L) lua_pop(L, 1);
        }
    }
}

// Events noticed by looking: another document in front, another mode, the
// text or the cursor changed. And boxes that go when the cursor moves.
void App::script_watch() {
    ScriptUi& s = *script_;
    const Doc& d = *pane_->doc;
    const char mode = script_mode_char();
    if (!s.floats.empty()) {
        const size_t had = s.floats.size();
        std::erase_if(s.floats, [&](const ScriptUi::Float& f) {
            if (f.close == kCloseNever) return false;
            if (f.doc != d.id) return true;
            return f.close == kCloseMove && f.cursor != d.ed.cursor();
        });
        if (s.floats.size() != had) dirty_ = true;
    }
    if (!(s.mask & kWatched)) return;
    if (!s.seen) {
        s.seen = true;
        s.seen_doc = d.id;
        s.seen_rev = s.seen_rev_i = d.ed.revision();
        s.seen_cursor = d.ed.cursor();
        if (!script_modes_) s.seen_mode = mode;
        return;
    }
    const u64 id = d.id, rev = d.ed.revision(), cur = d.ed.cursor();
    const std::string path = d.ed.path;
    if (id != s.seen_doc) {
        const u64 old = s.seen_doc;
        s.seen_doc = id, s.seen_rev = s.seen_rev_i = rev, s.seen_cursor = cur;
        if (s.mask & bit(kEvBufLeave))
            if (Doc* o = find_doc(old)) script_fire(kEvBufLeave, old, o->ed.path, o->ed.path);
        if (!script_ || !script_->L) return;
        script_fire(kEvBufEnter, id, path, path);
        return;
    }
    if (script_modes_ && mode != s.seen_mode) {  // (a change Vim was not asked for by a key: the mouse)
        script_mode_seen();
        script_tick_queue();
        if (!script_ || !script_->L) return;
    }
    // (As Vim keeps them: TextChangedI against the last time it was said in
    // Insert mode, TextChanged against the last time in any other, so that
    // what was typed is a change once Insert mode is left.)
    const bool typing = mode == 'i' || mode == 'R';
    u64& last = typing ? s.seen_rev_i : s.seen_rev;
    if (rev != last) {
        last = rev;
        script_fire(typing ? kEvTextChangedI : kEvTextChanged, id, path, path);
        if (!script_ || !script_->L) return;
    }
    if (cur != s.seen_cursor) {
        s.seen_cursor = cur;
        script_fire(typing ? kEvCursorMovedI : kEvCursorMoved, id, path, path);
    }
}

void App::script_expire() {
    ScriptUi& s = *script_;
    // (A program past its timeout, blit.system's: its end is told as any is.
    // Also while a script is stopped by the debugger.)
    for (auto& [id, calls] : s.job_calls)
        if (calls.until && now_ns() >= calls.until) {
            calls.until = 0;
            if (s.jobs) s.jobs->stop(id);
        }
    if (s.toasts.empty() && s.floats.empty()) return;
    const u64 now = now_ns();
    const size_t toasts = s.toasts.size(), floats = s.floats.size();
    for (size_t i = s.toasts.size(); i-- > 0;)  // (one with an offer: kept with its message: toast_drop)
        if (s.toasts[i].until && !s.toasts[i].held && now >= s.toasts[i].until) toast_drop(i, false);
    std::erase_if(s.floats, [&](const ScriptUi::Float& f) { return f.until && now >= f.until; });
    if (s.toasts.size() != toasts || s.floats.size() != floats) dirty_ = true;
}

// How long the loop may sleep before something here is due (-1: as long as it likes).
int App::script_wait_ms() const {
    const ScriptUi& s = *script_;
    // (Nothing of the scripts' own is due while one is stopped by the debugger.)
    if (!s.held && (s.reload || !s.queue.empty() || !s.backlog.empty() || !s.reload_wanted.empty() || !s.unload_wanted.empty() || ScriptApi::setups_waiting(s) || std::ranges::any_of(s.lives, &ScriptUi::Live::stopped))) return 0;
    u64 next = ~0ull;
    if (!s.pending.empty()) next = std::min(next, s.pending_until);
    if (!s.held)
        for (const ScriptUi::Timer& t : s.timers) next = std::min(next, t.due);
    for (const ScriptUi::Toast& t : s.toasts)
        if (t.until && !t.held) next = std::min(next, t.until);
    for (const auto& [id, calls] : s.job_calls)
        if (calls.until) next = std::min(next, calls.until);
    for (const ScriptUi::Float& f : s.floats)
        if (f.until) next = std::min(next, f.until);
    if (next == ~0ull) return -1;
    const u64 now = now_ns();
    return next <= now ? 0 : static_cast<int>(std::min<u64>((next - now + 999'999) / 1'000'000, 1'000'000));
}

// What background programs have said.
void App::script_jobs() {
    if (!script_ || !script_->L) return;
    ScriptUi& s = *script_;
    std::vector<JobEvent> events = std::move(s.backlog);
    s.backlog.clear();
    if (s.jobs)
        for (JobEvent& e : s.jobs->take()) events.push_back(std::move(e));
    if (s.there_said.exchange(false)) {  // (another machine's: blit.system's host)
        std::lock_guard lock(s.there_mu);
        for (JobEvent& e : s.there_events) events.push_back(std::move(e));
        s.there_events.clear();
    }
    for (const JobEvent& e : events)
        if (e.kind == JobEvent::kExit && e.id >= ScriptUi::kThereFirst) s.there_runs.erase(e.id);
    if (s.held) {  // (a script is stopped: only what blit itself ran is heard of; the scripts' wait, in the order they came)
        const auto theirs = std::stable_partition(events.begin(), events.end(), [&](const JobEvent& e) { return s.native_jobs.contains(e.id); });
        s.backlog.insert(s.backlog.end(), std::make_move_iterator(theirs), std::make_move_iterator(events.end()));
        events.erase(theirs, events.end());
    } else {
        script_lsp_answers();  // (those that came while one was)
        if (!script_ || !script_->L) return;
    }
    for (JobEvent& e : events) {
        if (!script_ || !script_->L) return;
        if (auto mine = s.native_jobs.find(e.id); mine != s.native_jobs.end()) {  // (blit's own: only how it ended)
            if (e.kind != JobEvent::kExit) continue;
            auto done = std::move(mine->second.done);
            const u64 row = mine->second.row;
            s.native_jobs.erase(mine);
            running_jobs().work_over(row, [&] { done(e.code, e.out, e.err); });
            continue;
        }
        auto it = s.job_calls.find(e.id);
        if (it == s.job_calls.end()) continue;
        ScriptUi::JobCalls calls = it->second;
        const AskedScope asked(user_asked_, calls.asked);
        lua_State* L = s.L;
        if (e.kind == JobEvent::kOut || e.kind == JobEvent::kErr) {
            const int fn = e.kind == JobEvent::kOut ? calls.out : calls.err;
            if (fn == LUA_NOREF) continue;
            lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
            lua_pushlstring(L, e.out.data(), e.out.size());
            script_call(1, 0, e.kind == JobEvent::kOut ? "stdout" : "stderr");
            continue;
        }
        s.job_calls.erase(it);
        s.unref(calls.out);
        s.unref(calls.err);
        if (!calls.give) script_system_done(calls.owner, calls.program, calls.show, e.code, e.out, e.err);
        if (!script_ || !script_->L) return;
        if (calls.exit == LUA_NOREF) continue;
        lua_rawgeti(L, LUA_REGISTRYINDEX, calls.exit);
        luaL_unref(L, LUA_REGISTRYINDEX, calls.exit);
        if (calls.give) {
            script_call(calls.give(L, e), 0, "blit.http");
            continue;
        }
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, e.code);
        lua_setfield(L, -2, "code");
        lua_pushlstring(L, e.out.data(), e.out.size());
        lua_setfield(L, -2, "stdout");
        lua_pushlstring(L, e.err.data(), e.err.size());
        lua_setfield(L, -2, "stderr");
        script_call(1, 0, "blit.system");
    }
}

// A plugin's program (blit.system) ended, where it can be seen: a failure
// is kept for :messages whatever the plugin does with it, and with
// show = true its output is too, and a failure is a toast.
void App::script_system_done(const std::string& owner, const std::string& program, bool show, int code, std::string_view out, std::string_view err) {
    const std::string who = (owner.empty() ? std::string("init.lua") : owner) + ": " + program;
    const std::string o = std::string(str_trim_right(out, "\r\n")), e = std::string(str_trim_right(err, "\r\n"));
    if (code == 0) {
        if (show && (!o.empty() || !e.empty())) keep_message(who + ":\n" + o + (o.empty() || e.empty() ? "" : "\n") + e, kInfo);
        return;
    }
    const std::string text = who + (code < 0 ? " could not run" : " exited with code " + std::to_string(code));
    const std::string& why = e.empty() ? o : e;
    const std::string detail = why.empty() ? text : text + ":\n" + why;
    if (show) notify(text, kWarn, detail);
    else keep_message(detail, kWarn);
}

// At the end: VimLeavePre, then everything goes.
void App::script_stop() {
    if (!script_) return;
    if (script_->L && (script_->mask & bit(kEvVimLeavePre))) script_fire(kEvVimLeavePre, pane_->doc->id, pane_->doc->ed.path, {});
    script_shutdown(false);
}

void App::script_close_floats() {
    if (!script_ || script_->floats.empty()) return;
    std::erase_if(script_->floats, [](const ScriptUi::Float& f) { return f.close == kCloseEsc || f.close == kCloseMove; });
    dirty_ = true;
}

// All a script call changes in a document is one undo step.
void App::script_group(Doc& d) {
    ScriptUi& s = *script_;
    if (s.depth == 0 || std::find(s.grouped.begin(), s.grouped.end(), d.id) != s.grouped.end()) return;
    d.ed.begin_group();
    s.grouped.push_back(d.id);
}

// Replaces bytes of a document for a script, the cursor kept where it was
// in the text around.
void App::script_replace(Doc& d, u64 start, u64 end, std::string_view text) {
    script_group(d);
    Editor& ed = d.ed;
    const u64 cur = ed.cursor(), anchor = ed.anchor();
    auto moved = [&](u64 at) {
        if (at < start) return at;
        if (at >= end) return at - (end - start) + text.size();
        return start;
    };
    ed.replace(start, end, text);
    const u64 c = std::min(moved(cur), ed.buf.size()), a = std::min(moved(anchor), ed.buf.size());
    ed.move_to(a, false);
    if (c != a) ed.move_to(c, true);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    dirty_ = true;
}

void App::script_put(Doc& d, u64 start, u64 end, std::string_view text) {
    // Only what differs is changed: the bytes the old and the new have in
    // common at either end stay (and so do marks and the cursor in them,
    // and the change a language server is told of is small).
    Editor& ed = d.ed;
    const u64 old_len = end - start;
    u64 same_front = 0;
    for (Buffer::Reader r = ed.buf.reader(start); same_front < old_len && same_front < text.size() && !r.at_end();) {
        const std::string_view c = r.chunk();
        const size_t k = static_cast<size_t>(std::min<u64>({c.size(), old_len - same_front, text.size() - same_front}));
        const size_t eq = static_cast<size_t>(std::mismatch(c.begin(), c.begin() + static_cast<std::ptrdiff_t>(k), text.begin() + static_cast<std::ptrdiff_t>(same_front)).first - c.begin());
        same_front += eq;
        if (eq < k) break;
        r.advance(static_cast<u32>(k));
    }
    u64 same_back = 0;
    char tail[4096];
    while (same_front + same_back < old_len && same_front + same_back < text.size()) {
        const u64 k = std::min<u64>({sizeof tail, old_len - same_front - same_back, text.size() - same_front - same_back});
        ed.buf.read(end - same_back - k, tail, k);
        u64 eq = 0;
        while (eq < k && tail[k - 1 - eq] == text[text.size() - 1 - same_back - eq]) ++eq;
        same_back += eq;
        if (eq < k) break;
    }
    if (same_front + same_back == old_len && same_front + same_back == text.size()) return;  // no change at all
    // (Whole characters, and whole line breaks: é for è keeps no lone first
    // byte, and "\r\n" is one break to a server.)
    const auto old_at = [&](u64 i) {
        char c = 0;
        return ed.buf.read(start + i, &c, 1) == 1 ? c : '\0';
    };
    const auto splits = [](char before, char after) { return is_cont(static_cast<u8>(after)) || (before == '\r' && after == '\n'); };
    const auto cut_in = [&](u64 at_old, u64 at_new) {
        return (at_old > 0 && at_old < old_len && splits(old_at(at_old - 1), old_at(at_old))) ||
               (at_new > 0 && at_new < text.size() && splits(text[at_new - 1], text[at_new]));
    };
    while (same_front > 0 && cut_in(same_front, same_front)) --same_front;
    while (same_back > 0 && cut_in(old_len - same_back, text.size() - same_back)) --same_back;
    script_replace(d, start + same_front, end - same_back, text.substr(same_front, text.size() - same_front - same_back));
}

// ---------------------------------------------------------------- pipes and what scripts keep

// What a step is told of the text it is given: a table, on the stack.
void App::script_pipe_about(const Doc& d) {
    lua_State* L = script_->L;
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, static_cast<lua_Integer>(d.id));
    lua_setfield(L, -2, "buf");
    lua_pushlstring(L, d.ed.path.data(), d.ed.path.size());
    lua_setfield(L, -2, "file");
    const std::string lang = doc_language(d);
    lua_pushlstring(L, lang.data(), lang.size());
    lua_setfield(L, -2, "filetype");
}

void App::script_pipe(std::string_view pipe, const Doc& d, std::string* text) {
    if (!script_ || !script_->L) return;
    ScriptUi& s = *script_;
    if (std::ranges::none_of(s.pipe_steps, [&](const ScriptUi::PipeStep& p) { return p.pipe == pipe; }) || !script_lib("pipe", "_text")) return;
    lua_State* L = s.L;
    lua_pushlstring(L, pipe.data(), pipe.size());
    lua_pushlstring(L, text->data(), text->size());
    script_pipe_about(d);
    s.pipe_at = 0;
    if (script_call(3, 1, ("the \"" + std::string(pipe) + "\" pipe").c_str())) {
        if (is_str(L, -1)) *text = std::string(str_at(L, -1));
        lua_pop(L, 1);
        for (ScriptUi::PipeStep& p : s.pipe_steps)
            if (p.pipe == pipe) p.fails = 0;
        return;
    }
    // (The step it failed in counted, as a handler is: three times in a row, and it is taken out.)
    const auto failed = [&] { return std::ranges::find(s.pipe_steps, s.pipe_at, &ScriptUi::PipeStep::id); };
    auto it = failed();
    if (it == s.pipe_steps.end()) return;
    u32 fails = it->fails;
    const std::string owner = it->owner;
    const bool off = script_strike(false, fails, owner, "its step in the \"" + std::string(pipe) + "\" pipe");
    it = failed();  // (its plugin may have been unloaded for it)
    if (it == s.pipe_steps.end()) return;
    it->fails = fails;
    if (off) {
        s.unref(it->step);
        s.pipe_steps.erase(it);
    }
}

bool App::keeps_state() const { return !(opt_.bench || opt_.script || opt_.shot || opt_.drive || opt_.off_w > 0 || opt_.info || opt_.headless); }

std::string App::script_store_path(const std::string& name, const std::string& project) const {
    // (The tests' own place for blit's state is for this too.)
    const char* own = std::getenv("BLIT_STATE_DB");
    if (!(own && *own) && !keeps_state()) return {};
    if (!project.empty()) {
        return project_state(from_tilde(project), "scripts.db");
    }
    if (own && *own) return parent_of(own) + "/lua/" + name;
    const std::string dir = blit_state_dir();
    return dir.empty() ? std::string() : dir + "/lua/" + name;
}

void App::script_stores_leave(bool said) {
    for (const auto& [name, store] : script_->stores)
        if (store && store->leave() && said) notify("blit.db.transaction: it was still open when the script stopped running (a task cannot wait inside one): undone", kError);
}

// Where a message's clicks go (toast_mouse_down), for the inspector of blit's own interface.
static void toast_regions(const FrameDesc& fd, const ScriptUi::Toast& t, PaintSite at = PaintSite::current()) {
    paint_ground(fd, PaintPart::kToasts, {t.x, t.y, t.x + t.w, t.y + t.h}, "message", at);
    paint_hit(fd, PaintPart::kToasts, {t.close_box[0], t.close_box[1], t.close_box[0] + t.close_box[2], t.close_box[1] + t.close_box[3]}, "close", {}, {}, at);
    if (t.act) paint_hit(fd, PaintPart::kToasts, {t.act_box[0], t.act_box[1], t.act_box[0] + t.act_box[2], t.act_box[1] + t.act_box[3]}, "button", t.action, {}, at);
}

// ---------------------------------------------------------------- drawing

void App::script_layout(int w, int h, FrameDesc& fd) {
    ScriptUi& s = *script_;
    Font& font = *font_;
    const Look lk = look();
    const int cw = font.cell_w(), ch = font.cell_h(), pad_x = lk.edge, pad_y = lk.pad_y, gap = lk.gap;
    const float border = static_cast<float>(lk.hair);

    // Floating boxes.
    for (ScriptUi::Float& f : s.floats) {
        if (fd.popup_count >= kMaxPopups) break;
        if (!f.until && f.timeout_ns) f.until = now_ns() + f.timeout_ns;
        u32 widest = width_of(f.title);
        for (const std::string& l : f.lines) widest = std::max(widest, width_of(l));
        const u32 room_cols = static_cast<u32>(std::max(10, (w * 9 / 10 - 2 * pad_x) / cw));
        const u32 room_rows = static_cast<u32>(std::max(2, (h * 7 / 10 - 2 * pad_y) / ch));
        const u32 cols = std::clamp<u32>(f.width ? f.width : widest, 1, room_cols);
        const u32 title_rows = f.title.empty() ? 0 : 1;
        const u32 rows = std::clamp<u32>(f.height ? f.height : static_cast<u32>(f.lines.size()) + title_rows, 1, room_rows);
        if (f.dirty || f.font != font.generation() || f.made_cols != cols || f.made_rows != rows) {
            f.dirty = false;
            f.font = font.generation();
            f.made_cols = cols;
            f.made_rows = rows;
            f.box.resize(cols, rows);
            // (What is wider than the box ends in an ellipsis.)
            auto fit = [cols](const std::string& t) { return width_of(t) > cols ? fit_text(t, cols) : t; };
            if (title_rows) put(f.box, font, 0, 0, fit(f.title), ink::kHeading);
            for (u32 r = title_rows; r < rows && r - title_rows < f.lines.size(); ++r) f.box.put(font, r, 0, fit(f.lines[r - title_rows]), f.ink);
        }
        Popup& p = fd.popups[fd.popup_count++];
        p.cols = cols;
        p.rows = rows;
        p.cells = f.box.cells.data();
        paint_sites(p, f.box);
        p.pad_x = pad_x;
        p.pad_y = pad_y;
        p.w = static_cast<int>(cols) * cw + 2 * pad_x;
        p.h = static_cast<int>(rows) * ch + 2 * pad_y;
        p.border_px = border;
        p.ui = true;  // (a script's box: in the UI face, but for what it marks as code)
        p.code_from = f.box.code_rows();
        const int bottom = h - vim_px() - status_px();
        switch (f.at) {
            case kAtCenter:
                p.x = (w - p.w) / 2;
                p.y = std::max(0, (h - p.h) / 3);
                break;
            case kAtEditor:
                p.x = f.col >= 0 ? f.col * cw : w + f.col * cw - p.w;
                p.y = f.row >= 0 ? f.row * ch : h + f.row * ch - p.h;
                break;
            case kAtTopRight:
                p.x = w - p.w - gap;
                p.y = tabs_px() + gap;
                break;
            case kAtBottomRight:
                p.x = w - p.w - gap;
                p.y = bottom - p.h - gap;
                break;
            default: {  // under the cursor (over it if there is no room below)
                const Pane& pn = *pane_;
                const int cx = pn.text_x + pad_x_ + static_cast<int>(pn.cur_x) * cw - static_cast<int>(std::lround(pn.scroll_x));
                const int cy = pn.text_y + static_cast<int>(pn.cur_row) * ch - static_cast<int>(std::lround(pn.scroll_y));
                p.x = cx - pad_x;
                p.y = cy + ch + gap;
                if (p.y + p.h > bottom && cy - p.h - gap >= 0) p.y = cy - p.h - gap;
                break;
            }
        }
        p.x = std::clamp(p.x, 0, std::max(0, w - p.w));
        p.y = std::clamp(p.y, 0, std::max(0, h - p.h));
        fx_float(p, kFxScript);
    }

    // Messages, from the bottom right upward: over the text, not over the
    // newest lines of a terminal or a run's output along the bottom right
    // (above that split, if it leaves room), where what failed is said.
    int y = h - vim_px() - status_px() - gap;
    {
        const u32 win = pane_ ? pane_->win : 0;
        const int base = y;
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->floating || p->win != win || !p->doc || !p->doc->term) continue;
            if (p->x1 < w - right_px() - pt(40) || p->y1 < base - pt(40) || p->y0 < h / 3) continue;
            y = std::min(y, p->y0 - gap);
        }
    }
    const u64 now = now_ns();
    for (size_t i = s.toasts.size(); i-- > 0;) {
        if (fd.popup_count >= kMaxPopups) break;
        ScriptUi::Toast& t = s.toasts[i];
        if (t.font != font.generation()) {
            t.font = font.generation();
            // Wrapped at 60 columns; at most 12 lines, the last ending in an
            // ellipsis if there was more.
            std::vector<std::string> lines;
            bool more = false;
            // (The home folder as ~, as the status bar has it; said again: how many times.)
            std::string said = tilde_text(t.text);
            if (t.times > 1) {
                const size_t nl = said.find('\n');
                said.insert(nl == std::string::npos ? said.size() : nl, "  (" + std::to_string(t.times) + "\xC3\x97)");
            }
            for (const std::string& line : split_lines(said)) {
                if (lines.size() >= 12) {
                    more = more || !line.empty();
                    continue;
                }
                std::string_view rest = line;
                while (width_of(rest) > 60 && lines.size() < 12) {
                    size_t cut = 0;
                    u32 width = 0;
                    const u8* p = reinterpret_cast<const u8*>(rest.data());
                    while (cut < rest.size()) {
                        const Decoded d = decode_utf8(p + cut, rest.size() - cut);
                        width += cp_width(d.cp);
                        if (width > 60) break;
                        cut += d.len;
                    }
                    // (Broken after a space, else after a path's slash: never inside a word.)
                    size_t space = rest.substr(0, cut).rfind(' ');
                    if (space == std::string_view::npos || space <= 20) space = rest.substr(0, cut).rfind('/');
                    if (space != std::string_view::npos && space > 20) cut = space + 1;
                    lines.emplace_back(rest.substr(0, cut));
                    rest.remove_prefix(cut);
                }
                if (lines.size() < 12) lines.emplace_back(rest);
                else more = more || !rest.empty();
            }
            while (lines.size() > 1 && lines.back().empty()) lines.pop_back();
            if (more) lines.back() += "\xE2\x80\xA6";
            if (more && !t.act) {  // (cut: the whole of it a click away, among the messages kept)
                t.action = "All of it";
                t.act = [this] { messages_show(); };
            }
            const std::string button = t.action.empty() ? std::string() : "[ " + t.action + " ]";
            u32 widest = std::max<u32>(1, width_of(button));
            for (size_t r = 0; r < lines.size(); ++r) widest = std::max(widest, width_of(lines[r]) + (r == 0 ? 2 : 0));  // (the first: room for its x)
            t.box.resize(widest, static_cast<u32>(lines.size() + (button.empty() ? 0 : 1)));
            const u32 ink = t.level == kError ? kInkDiagnostic : t.level == kWarn ? kInkDiagnostic + 1 : 0;
            for (u32 r = 0; r < lines.size(); ++r) t.box.put(font, r, 0, lines[r], ink);
            t.box.put(font, 0, widest - 1, "\xC3\x97", kInkMuted);  // (its close button)
            if (!button.empty()) t.box.put(font, static_cast<u32>(lines.size()), widest - width_of(button), button, kInkAccent, Font::kBold);
        }
        if (!t.until) t.until = now + (t.act ? 20'000'000'000ull : t.level == kError ? 10'000'000'000ull : t.level == kWarn ? 6'000'000'000ull : 4'000'000'000ull);
        if (ui_ && studio_on()) {
            // The studio frame's: a calm card, a dot of the level's colour,
            // the words in the UI typeface wrapped to a width that reads
            // (the first line in the text's colour, the rest quieter), the
            // project's files by their place in it, and its button as a link.
            UiPaint& ui = *ui_;
            const float text_pt = 12;
            const int inner = pt(330), lh = pt(17), dot_room = pt(18), px = pt(14);
            if (t.ui_scale != pt(100) || t.ui_lines.empty()) {
                t.ui_scale = pt(100);
                t.ui_lines.clear();
                std::string said = t.text;
                if (const std::string* root = panel_root(); root && root->size() > 1)
                    for (size_t at; (at = said.find(*root + "/")) != std::string::npos;) said.erase(at, root->size() + 1);
                said = tilde_text(said);
                if (t.times > 1) said += "  (" + std::to_string(t.times) + "\xC3\x97)";
                bool more = false;
                for (const std::string& line : split_lines(said)) {
                    if (t.ui_lines.size() >= 8 && line.empty()) continue;
                    more = more || !str_wrap(line, 8, [&](std::string_view part) { return ui.text_w(part, text_pt) <= inner; }, &t.ui_lines);
                }
                while (t.ui_lines.size() > 1 && t.ui_lines.back().empty()) t.ui_lines.pop_back();
                if (more) {  // (cut: said so, and the whole of it a click away, as in the plain frame)
                    std::string& last = t.ui_lines.back();
                    while (!last.empty() && ui.text_w(last + "\xE2\x80\xA6", text_pt) > inner) {
                        size_t at = last.size() - 1;  // (its last character off)
                        while (at > 0 && is_cont(static_cast<u8>(last[at]))) --at;
                        last.resize(at);
                    }
                    last += "\xE2\x80\xA6";
                    if (!t.act) {
                        t.action = "All of it";
                        t.act = [this] { messages_show(); };
                        t.until = std::max<u64>(t.until, now + 20'000'000'000ull);
                    }
                }
            }
            static constexpr u32 kNone = 0;
            const int close_room = pt(22);  // (its close button, at the top right)
            int widest = t.action.empty() ? 0 : ui.text_w(t.action + " \xE2\x86\x92", text_pt, true);
            for (const std::string& l : t.ui_lines) widest = std::max(widest, std::min(inner, ui.text_w(l, text_pt)));
            const int cw_px = px + dot_room + widest + close_room + pt(4);
            const int ch_px = pt(10) * 2 + static_cast<int>(t.ui_lines.size()) * lh + (t.action.empty() ? 0 : pt(22));
            Popup& p = fd.popups[fd.popup_count++];
            p.cols = p.rows = 1;
            p.cells = &kNone;
            p.w = cw_px;
            p.h = ch_px;
            p.pad_x = p.w;
            p.x = std::max(0, w - p.w - gap - right_px());
            y -= p.h;
            p.y = std::max(0, y);
            y -= gap;
            p.border_px = border;
            t.x = p.x, t.y = p.y, t.w = p.w, t.h = p.h;
            p.ui = true;
        fx_float(p, kFxToast);
            p.radius = look().pill;
            const Chrome c = chrome();
            ui.over_popups();
            ui.clip(p.x, p.y, p.x + p.w, p.y + p.h);
            const float* ink = t.level == kError ? c.red : t.level == kWarn ? c.amber : c.blue;
            const int dot = pt(7);
            ui.rect(p.x + px, p.y + pt(10) + (lh - dot) / 2, dot, dot, ink);  // (a square lamp, in the theme's colour for its level)
            int ty = p.y + pt(10);
            for (size_t li = 0; li < t.ui_lines.size(); ++li) {
                ui.text(p.x + px + dot_room, ty, lh, t.ui_lines[li], text_pt, li == 0 ? c.text : c.muted, false, inner);
                ty += lh;
            }
            if (!t.action.empty()) {
                const int bw = ui.text(p.x + px + dot_room, ty + pt(3), pt(19), t.action + " \xE2\x86\x92", text_pt, c.accent, true);
                t.act_box[0] = p.x + px + dot_room - pt(4), t.act_box[1] = ty, t.act_box[2] = bw + pt(8), t.act_box[3] = pt(22);
            } else {
                t.act_box[2] = 0;
            }
            // (The close button: a small x, on a wash while the pointer is on it.)
            const int cs = pt(18), cx = p.x + p.w - pt(4) - cs, cy = p.y + pt(6);
            t.close_box[0] = cx, t.close_box[1] = cy, t.close_box[2] = cs, t.close_box[3] = cs;
            const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
            if (mx >= cx && mx < cx + cs && my >= cy && my < cy + cs) ui.rect(cx, cy, cs, cs, c.hover, static_cast<float>(pt(3)));
            toast_regions(fd, t);
            ui.icon(UiIcon::kClose, cx + (cs - pt(10)) / 2, cy + (cs - pt(10)) / 2, pt(10), c.muted);
            ui.unclip();
            continue;
        }
        Popup& p = fd.popups[fd.popup_count++];
        p.cols = t.box.cols;
        p.rows = t.box.rows;
        p.cells = t.box.cells.data();
        paint_sites(p, t.box);
        p.pad_x = pad_x;
        p.pad_y = pad_y;
        p.w = static_cast<int>(p.cols) * cw + 2 * pad_x;
        p.h = static_cast<int>(p.rows) * ch + 2 * pad_y;
        p.x = std::max(0, w - p.w - gap);
        y -= p.h;
        p.y = std::max(0, y);
        y -= gap;
        p.border_px = border;
        t.x = p.x, t.y = p.y, t.w = p.w, t.h = p.h;
        // (Its close button, the last cell of its first row; its button, the last row's end.)
        t.close_box[0] = p.x + pad_x + static_cast<int>(p.cols - 1) * cw, t.close_box[1] = p.y + pad_y, t.close_box[2] = cw, t.close_box[3] = ch;
        if (t.act) {
            const int bw = static_cast<int>(width_of("[ " + t.action + " ]")) * cw;
            t.act_box[0] = p.x + pad_x + static_cast<int>(p.cols) * cw - bw, t.act_box[1] = p.y + pad_y + static_cast<int>(p.rows - 1) * ch, t.act_box[2] = bw, t.act_box[3] = ch;
        } else {
            t.act_box[2] = 0;
        }
        toast_regions(fd, t);
        fx_float(p, kFxToast);
    }
}

bool App::programs_busy() const { return !host_runs_.empty() || (script_ && !script_->native_jobs.empty()); }

bool App::script_busy() {
    if (!script_ || !script_->L) return false;
    const ScriptUi& s = *script_;
    if (!s.pending.empty() || !s.queue.empty() || !s.backlog.empty() || (s.jobs && (s.jobs->running() > 0 || s.jobs->waiting())) || !s.job_calls.empty() || !s.native_jobs.empty() || !s.there_runs.empty() || s.there_said || !s.tasks.empty()) return true;
    if (script_marks().wait_ms() == 0 || script_docs().wait_ms() == 0) return true;
    for (const ScriptUi::Timer& t : s.timers)
        if (!t.every) return true;
    return false;
}

// Where things stand, for the tests: the mode, the bottom line, the
// mappings, commands and handlers there are, and the boxes on show.
std::string App::script_dump() {
    if (!script_) return "no scripts";
    ScriptUi& s = *script_;
    std::string out = std::string(s.L ? "lua" : "no lua") + " | maps " + std::to_string(s.maps.all().size()) + " | commands " + std::to_string(s.commands.size()) +
                      " | handlers " + std::to_string(s.handlers.size()) + " | timers " + std::to_string(s.timers.size()) + " | floats " + std::to_string(s.floats.size());
    for (const ScriptUi::Float& f : s.floats) out += " [" + (f.lines.empty() ? std::string() : f.lines[0]) + "]";
    out += " | toasts " + std::to_string(s.toasts.size());
    return out;
}

// A script's sign in the gutter.
u32 App::script_gutter(const Doc& d, u64 line) { return script_ ? script_marks().sign(d, line) : 0; }
u64 App::script_gutter_gen() { return script_ ? script_marks().signs_gen() : 0; }

// A click on a plugin's sign: SignClick, its match the sign's namespace (or
// its provider's id, blit.marks.add), its data {line = (from 1), ns = (the
// namespace's number, 0 for a provider's)}.
bool App::script_sign_click(const SDL_MouseButtonEvent& b) {
    if (!script_ || !script_->L || !(script_->mask & bit(kEvSignClick)) || b.button != SDL_BUTTON_LEFT || !cfg_.line_numbers) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_), cw = text_cw(), ch = text_ch();
    if (px < pane_->x0 || px >= pane_->x0 + cw + look().edge || py < pane_->text_y || py >= pane_->y1) return false;
    const i64 y = py - pane_->text_y + std::llround(pane_->scroll_y);
    if (y < 0 || static_cast<u64>(y / ch) >= view_line_count()) return false;
    const u64 line = line_of_row(static_cast<u64>(y / ch));
    Doc& d = *pane_->doc;
    if (bool mine = false; !gutter_sign(d, line, *font_, &mine) || !mine) return false;  // (what is drawn there is the click's)
    ScriptUi& s = *script_;
    std::string name;
    i64 ns = 0;
    if (!script_marks().sign_of(d, line, &name, &ns)) return false;
    lua_State* L = s.L;
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, static_cast<lua_Integer>(line + 1));
    lua_setfield(L, -2, "line");
    lua_pushinteger(L, static_cast<lua_Integer>(ns));
    lua_setfield(L, -2, "ns");
    const u64 id = d.id;
    script_fire(kEvSignClick, id, d.address(), name, -1);
    if (script_ && script_->L == L) lua_pop(L, 1);
    dirty_ = true;
    return true;
}

// The messages (toasts): a click, one dropped, their room, the mouse over
// them, and what the tests ask of them.

// A click on a message: its close button shuts it; its button (only the
// button: a click to get rid of a message must never do what it offers)
// does what it says; anywhere else on it, nothing (the click is the
// message's, not the text's under it).
bool App::toast_mouse_down(const SDL_MouseButtonEvent& b) {
    if (!script_ || b.button != SDL_BUTTON_LEFT) return false;
    const int x = static_cast<int>(b.x * density_), y = static_cast<int>(b.y * density_);
    auto in = [&](const int* r) { return r[2] > 0 && x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3]; };
    auto& ts = script_->toasts;
    for (size_t i = ts.size(); i-- > 0;) {
        const ScriptUi::Toast& t = ts[i];
        if (t.w <= 0 || x < t.x || x >= t.x + t.w || y < t.y || y >= t.y + t.h) continue;
        if (in(t.close_box)) {
            toast_drop(i, false);
        } else if (t.act && in(t.act_box)) {
            auto act = t.act;
            ts.erase(ts.begin() + static_cast<std::ptrdiff_t>(i));
            toast_hover(-1, -1);
            act();
        }
        dirty_ = true;
        return true;
    }
    return false;
}

// A message gone from the boxes: closed, pushed out by others, or its time
// up. An offer on it not taken (Install, Trust, Debug the core) stays with
// the message in the Messages list, where its button still works.
void App::toast_drop(size_t i, bool taken) {
    if (!script_ || i >= script_->toasts.size()) return;
    ScriptUi& s = *script_;
    ScriptUi::Toast t = std::move(s.toasts[i]);
    s.toasts.erase(s.toasts.begin() + static_cast<std::ptrdiff_t>(i));
    if (!taken && t.act && t.action != "All of it") offer_keep(t.text, t.action, t.act);
    if (s.toasts.empty()) toast_hover(-1, -1);
    dirty_ = true;
}

void App::offer_keep(const std::string& text, const std::string& action, std::function<void()> act) {
    ScriptUi& s = *script_;
    std::erase_if(s.offers, [&](const ScriptUi::Offer& o) { return o.text == text; });
    s.offers.push_back({text, action, std::move(act)});
    if (s.offers.size() > 20) s.offers.erase(s.offers.begin());
}

// Room for the message just added: three on show at most. The one just
// added always shows; of the others a plain note goes first, then a
// warning, then an error, and a message with a button last (its offer
// kept: toast_drop), the oldest first of each.
void App::toast_room() {
    if (!script_) return;
    auto& ts = script_->toasts;
    while (ts.size() > 3) {
        size_t victim = 0;
        int low = 99;
        for (size_t i = 0; i + 1 < ts.size(); ++i) {
            const int rank = ts[i].act && ts[i].action != "All of it" ? 9 : ts[i].level;
            if (rank < low) low = rank, victim = i;
        }
        toast_drop(victim, false);
    }
}

// The pointer over the messages (px; -1 -1 for nowhere): their time stands
// still while it is, and starts again (with a moment more) once it leaves.
void App::toast_hover(int px, int py) {
    if (!script_) return;
    bool over = false;
    for (const ScriptUi::Toast& t : script_->toasts)
        if (t.w > 0 && px >= t.x && px < t.x + t.w && py >= t.y && py < t.y + t.h) over = true;
    const u64 now = now_ns();
    for (ScriptUi::Toast& t : script_->toasts) {
        if (over && !t.held) {
            t.held = true;
            t.left = t.until > now ? t.until - now : 0;
        } else if (!over && t.held) {
            t.held = false;
            if (t.until) t.until = now + std::max<u64>(t.left, 2'000'000'000ull);
        }
    }
}

// Esc, or "Dismiss the messages": every box shut (their offers kept).
bool App::toasts_dismiss() {
    if (!script_ || script_->toasts.empty()) return false;
    while (!script_->toasts.empty()) toast_drop(script_->toasts.size() - 1, false);
    return true;
}

// "Do what the message offers": the newest message with a button, its
// button; else the newest offer kept from one that went.
bool App::toast_act_newest() {
    if (!script_) return false;
    auto& ts = script_->toasts;
    for (size_t i = ts.size(); i-- > 0;)
        if (ts[i].act) {
            auto act = ts[i].act;
            ts.erase(ts.begin() + static_cast<std::ptrdiff_t>(i));
            toast_hover(-1, -1);
            dirty_ = true;
            act();
            return true;
        }
    if (!script_->offers.empty()) {
        auto act = std::move(script_->offers.back().act);
        script_->offers.pop_back();
        dirty_ = true;
        if (act) act();
        return true;
    }
    return false;
}

// The word of the offer kept with a message (by its text), or "".
std::string App::toast_offer(const std::string& text) const {
    if (!script_) return {};
    for (size_t i = script_->offers.size(); i-- > 0;)
        if (script_->offers[i].text == text) return script_->offers[i].action;
    return {};
}

// The kept offer of a message (by its text) taken: done, and kept no more.
bool App::toast_offer_take(const std::string& text) {
    if (!script_) return false;
    for (size_t i = script_->offers.size(); i-- > 0;)
        if (script_->offers[i].text == text) {
            auto act = std::move(script_->offers[i].act);
            script_->offers.erase(script_->offers.begin() + static_cast<std::ptrdiff_t>(i));
            dirty_ = true;
            if (act) act();
            return true;
        }
    return false;
}

std::string App::toast_dump() {
    std::string out;
    if (script_)
        for (const ScriptUi::Toast& t : script_->toasts) out += (out.empty() ? "" : " | ") + t.text + (t.action.empty() ? "" : " [" + t.action + "]");
    return out.empty() ? "no messages" : out;
}

void App::toast_click_newest() {
    if (!script_) return;
    auto& ts = script_->toasts;
    for (size_t i = ts.size(); i-- > 0;)
        if (ts[i].act) {
            auto act = ts[i].act;
            ts.erase(ts.begin() + static_cast<std::ptrdiff_t>(i));
            act();
            return;
        }
}

// For the tests: each message on show, newest first: where its box, its
// close button and its button were drawn (points), and whether its time
// stands still.
std::string App::toast_boxes_dump() {
    if (!script_ || script_->toasts.empty()) return "no messages";
    auto p = [&](int px) { return std::to_string(static_cast<int>(std::lround(px / density_))); };
    auto box = [&](const int* r) { return r[2] > 0 ? p(r[0]) + "," + p(r[1]) + " " + p(r[2]) + "x" + p(r[3]) : std::string("none"); };
    std::string out;
    for (size_t i = script_->toasts.size(); i-- > 0;) {
        const ScriptUi::Toast& t = script_->toasts[i];
        const int whole[4] = {t.x, t.y, t.w, t.h};
        out += (out.empty() ? "" : " | ") + t.text.substr(0, t.text.find('\n')) + ": box " + box(whole) + " close " + box(t.close_box) + " button " + box(t.act_box) +
               (t.held ? " held" : "");
    }
    return out;
}

// ---------------------------------------------------------------- muting messages by kind

// A message's kind: its first line, numbers as #, a path (a word with a
// slash in it) and a quoted word as ..., so that "Built in 3.2 s" and
// "Built in 41 s" are one kind, as are two files' "x/y.c: saved".
std::string App::notify_kind(const std::string& text) {
    const std::string line = text.substr(0, text.find('\n'));
    std::string out;
    for (size_t i = 0; i < line.size() && out.size() < 100;) {
        const char c = line[i];
        if (c >= '0' && c <= '9') {
            while (i < line.size() && ((line[i] >= '0' && line[i] <= '9') || ((line[i] == '.' || line[i] == ',') && i + 1 < line.size() && line[i + 1] >= '0' && line[i + 1] <= '9'))) ++i;
            out += '#';
            continue;
        }
        if (c == '"' || c == '\'') {
            const size_t close = line.find(c, i + 1);
            if (close != std::string::npos && close - i < 80) {
                out += c, out += "...", out += c;
                i = close + 1;
                continue;
            }
        }
        if (c != ' ') {
            const size_t end = std::min(line.find(' ', i), line.size());
            const std::string_view word(line.data() + i, end - i);
            if (word.find('/') != std::string_view::npos && word.size() > 1) {
                out += "...";
                if (word.back() == ':' || word.back() == ',') out += word.back();
                i = end;
                continue;
            }
        }
        out += c;
        ++i;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Muted: its kind is one of notify.muted, or it starts with one of them
// ("Git:" mutes every message that starts so).
bool App::notify_muted(const std::string& text) const {
    if (cfg_.notify_muted.empty()) return false;
    const std::string kind = notify_kind(text);
    for (const std::string& m : cfg_.notify_muted)
        if (!m.empty() && (kind == m || text.starts_with(m))) return true;
    return false;
}

// Kept in the settings (notify.muted, in overrides.conf), as the settings screen keeps one.
void App::notify_mute(const std::string& kind, bool mute) {
    if (kind.empty()) return;
    ConfigValue v;
    v.kind = ConfigValue::kList;
    v.list = cfg_.notify_muted;
    std::erase(v.list, kind);
    if (mute) v.list.push_back(kind);
    settings_write("notify.muted", &v);
    if (script_) std::erase_if(script_->toasts, [&](const ScriptUi::Toast& t) { return mute && !t.act && notify_kind(t.text) == kind; });
    keep_message(mute ? "Muted messages like \"" + kind + "\" (they stay in the messages' history; Unmute messages\xE2\x80\xA6 brings them back)" : "Unmuted messages like \"" + kind + "\"");
    dirty_ = true;
}

// The kinds of the messages kept, newest first, to mute one.
void App::mute_choose() {
    std::vector<std::string> kinds;
    if (script_)
        for (size_t i = script_->messages.size(); i-- > 0 && kinds.size() < 60;) {
            const std::string k = notify_kind(script_->messages[i]);
            if (!k.empty() && std::ranges::find(kinds, k) == kinds.end() && std::ranges::find(cfg_.notify_muted, k) == cfg_.notify_muted.end()) kinds.push_back(k);
        }
    if (kinds.empty()) return notify("No messages to mute yet");
    find_choose_items("Mute messages like", kinds, [this, kinds](const std::vector<int>& some) {
        for (const int i : some)
            if (static_cast<size_t>(i) < kinds.size()) notify_mute(kinds[static_cast<size_t>(i)], true);
    });
}

void App::unmute_choose() {
    const std::vector<std::string> kinds = cfg_.notify_muted;
    if (kinds.empty()) return notify("No kind of message is muted");
    find_choose_items("Unmute messages like", kinds, [this, kinds](const std::vector<int>& some) {
        for (const int i : some)
            if (static_cast<size_t>(i) < kinds.size()) notify_mute(kinds[static_cast<size_t>(i)], false);
    });
}

// A right click on a message: a menu to mute its kind (or see them all).
bool App::toast_menu(const SDL_MouseButtonEvent& b) {
    if (!script_ || b.button != SDL_BUTTON_RIGHT) return false;
    const int x = static_cast<int>(b.x * density_), y = static_cast<int>(b.y * density_);
    for (size_t i = script_->toasts.size(); i-- > 0;) {
        const ScriptUi::Toast& t = script_->toasts[i];
        if (t.w <= 0 || x < t.x || x >= t.x + t.w || y < t.y || y >= t.y + t.h) continue;
        const std::string kind = notify_kind(t.text);
        std::vector<ContextItem> items;
        items.push_back({"Mute messages like this", {}, [this, kind] { notify_mute(kind, true); }});
        items.push_back({"Show the messages", {}, [this] { messages_show(); }});
        plugins().context_open("toast", x, y, std::move(items));
        return true;
    }
    return false;
}

// init.lua's serial decoders (blit.serial.decoder): their names; bytes
// given to the one named (appemb.cpp), the frames it made of them (a list
// of strings, or of tables of named values) and the bytes it used (all of
// them, unless it said): 1, else 0 if it failed (said), -1 if there is
// none of that name (its plugin gone).
std::vector<std::string> App::script_serial_decoders() {
    std::vector<std::string> out;
    if (script_)
        for (const ScriptUi::SerialDecoder& sd : script_->serial_decoders) out.push_back(sd.name);
    return out;
}

int App::script_serial_decode(const std::string& name, const std::string& bytes, std::vector<FrameRow>* rows, i64* used) {
    if (!script_ || script_waits()) return -1;  // (what comes is kept until it can run)
    int fn = LUA_NOREF;
    for (const ScriptUi::SerialDecoder& sd : script_->serial_decoders)
        if (sd.name == name) fn = sd.fn;
    if (fn == LUA_NOREF) return -1;
    lua_State* L = script_->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
    lua_pushlstring(L, bytes.data(), bytes.size());
    const std::string what = "blit.serial.decoder(\"" + name + "\")";
    if (!script_call(1, 2, what.c_str())) return 0;
    if (lua_istable(L, -2)) {
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -2));
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, -2, i);
            FrameRow r;
            r.ns = StreamTab::wall_ns();
            if (lua_type(L, -1) == LUA_TSTRING) {
                r.fields.emplace_back("", std::string(script::str_at(L, -1)));
            } else if (lua_istable(L, -1)) {
                lua_pushnil(L);
                while (lua_next(L, -2)) {
                    if (lua_type(L, -2) == LUA_TSTRING) {
                        const std::string k(script::str_at(L, -2));
                        std::string v;
                        if (lua_type(L, -1) == LUA_TBOOLEAN) v = lua_toboolean(L, -1) ? "true" : "false";
                        else if (lua_type(L, -1) == LUA_TNUMBER || lua_type(L, -1) == LUA_TSTRING) {
                            size_t len = 0;
                            lua_pushvalue(L, -1);
                            const char* p = lua_tolstring(L, -1, &len);
                            v.assign(p ? p : "", len);
                            lua_pop(L, 1);
                        }
                        r.fields.emplace_back(k, v);
                    }
                    lua_pop(L, 1);
                }
                std::ranges::sort(r.fields, [](const auto& a, const auto& b) { return a.first < b.first; });
            }
            lua_pop(L, 1);
            if (!r.fields.empty()) rows->push_back(std::move(r));
        }
    }
    *used = static_cast<i64>(lua_isinteger(L, -1) ? lua_tointeger(L, -1) : static_cast<lua_Integer>(bytes.size()));
    lua_pop(L, 2);
    return 1;
}

namespace {

// A Lua value as JSON (tables to 8 deep: a list where it is one, else an
// object of its string keys).
void lua_json(lua_State* L, int i, json::Writer& w, int depth = 0) {
    i = lua_absindex(L, i);
    switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: w.value(static_cast<bool>(lua_toboolean(L, i))); return;
        case LUA_TNUMBER:
            if (lua_isinteger(L, i)) w.value(static_cast<i64>(lua_tointeger(L, i)));
            else w.value(static_cast<double>(lua_tonumber(L, i)));
            return;
        case LUA_TSTRING: {
            size_t n = 0;
            const char* p = lua_tolstring(L, i, &n);
            w.value(std::string_view(p, n));
            return;
        }
        case LUA_TTABLE: {
            if (depth > 8 || !lua_checkstack(L, 4)) {
                w.null();
                return;
            }
            const lua_Unsigned n = lua_rawlen(L, i);
            if (n > 0) {
                w.begin_array();
                for (lua_Unsigned k = 1; k <= n; ++k) {
                    lua_rawgeti(L, i, static_cast<lua_Integer>(k));
                    lua_json(L, -1, w, depth + 1);
                    lua_pop(L, 1);
                }
                w.end_array();
                return;
            }
            w.begin_object();
            lua_pushnil(L);
            while (lua_next(L, i)) {
                if (lua_type(L, -2) == LUA_TSTRING) {
                    size_t kn = 0;
                    const char* k = lua_tolstring(L, -2, &kn);
                    w.key(std::string_view(k, kn));
                    lua_json(L, -1, w, depth + 1);
                }
                lua_pop(L, 1);
            }
            w.end_object();
            return;
        }
        default: w.null(); return;
    }
}

}  // namespace

// A script's view of a debugged value (ScriptAccess::script_debug_view;
// appdebugview.cpp writes the report of what it gave).
bool App::debug_view_run(int fn, const std::string& type, const DebugValue& v, ScriptDebugView* out) {
    *out = {};
    if (!script_ || !script_->L || script_waits()) return false;
    const ScriptThrough through(*this);  // (the debugger's own rows are being made of it)
    lua_State* L = script_->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
    // (The value as a table: its name, type, value, address,
    // members in order, and fields by their names.)
    struct Push {
        static void node(lua_State* L, const DebugValue& n, int depth) {
            lua_createtable(L, 0, 8);
            lua_pushlstring(L, n.name.data(), n.name.size()), lua_setfield(L, -2, "name");
            lua_pushlstring(L, n.type.data(), n.type.size()), lua_setfield(L, -2, "type");
            lua_pushlstring(L, n.value.data(), n.value.size()), lua_setfield(L, -2, "value");
            lua_pushinteger(L, static_cast<lua_Integer>(n.addr)), lua_setfield(L, -2, "address");
            if (n.pointer) lua_pushinteger(L, static_cast<lua_Integer>(n.points)), lua_setfield(L, -2, "points");
            lua_createtable(L, static_cast<int>(n.kids.size()), 0);
            lua_createtable(L, 0, static_cast<int>(n.kids.size()));
            lua_Integer i = 0;
            for (const std::shared_ptr<DebugValue>& k : n.kids) {
                if (depth > 60 || !lua_checkstack(L, 8)) break;
                node(L, *k, depth + 1);
                lua_pushvalue(L, -1);
                lua_rawseti(L, -4, ++i);
                lua_setfield(L, -2, k->name.c_str());
            }
            lua_setfield(L, -3, "fields");
            lua_setfield(L, -2, "members");
        }
    };
    Push::node(L, v, 0);
    const std::string what = "blit.debug.view(\"" + type + "\")";
    if (!script_call(1, 1, what.c_str())) return false;
    std::string& kind = out->kind;
    std::string& text = out->text;
    if (lua_type(L, -1) == LUA_TSTRING) {
        text = script::str_at(L, -1);
    } else if (lua_istable(L, -1)) {
        kind = script::field_str(L, -1, "kind", "text");
        text = script::field_str(L, -1, "text");
    }
    // (A cell of a row: a string or number as Lua writes it.)
    auto at_str = [L](int i) {
        if (lua_type(L, i) == LUA_TBOOLEAN) return std::string(lua_toboolean(L, i) ? "true" : "false");
        if (lua_type(L, i) != LUA_TNUMBER && lua_type(L, i) != LUA_TSTRING) return std::string();
        lua_pushvalue(L, i);
        size_t len = 0;
        const char* p = lua_tolstring(L, -1, &len);
        std::string s(p ? p : "", len);
        lua_pop(L, 1);
        return s;
    };
    std::vector<std::string>& columns = out->columns;
    std::vector<std::vector<std::string>>& rows = out->rows;
    if (kind == "table" || kind == "plot") {
        if (script::field(L, -1, "columns") == LUA_TTABLE) columns = script::strings_at(L, -1);
        lua_pop(L, 1);
        // (rows: lists of cells, or tables of them by column; a plot's
        // values: a list of numbers, each a row of its index and it.)
        if (script::field(L, -1, "rows") == LUA_TTABLE) {
            const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
            for (lua_Integer r = 1; r <= n && r <= 100000; ++r) {
                lua_rawgeti(L, -1, r);
                std::vector<std::string> row;
                if (lua_istable(L, -1)) {
                    const lua_Integer m = static_cast<lua_Integer>(lua_rawlen(L, -1));
                    if (m > 0) {
                        for (lua_Integer c = 1; c <= m; ++c) lua_rawgeti(L, -1, c), row.push_back(at_str(-1)), lua_pop(L, 1);
                    } else {
                        for (const std::string& c : columns) script::field(L, -1, c.c_str()), row.push_back(at_str(-1)), lua_pop(L, 1);
                    }
                } else {
                    row.push_back(at_str(-1));
                }
                lua_pop(L, 1);
                rows.push_back(std::move(row));
            }
        }
        lua_pop(L, 1);
        if (script::field(L, -1, "values") == LUA_TTABLE) {
            const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
            for (lua_Integer r = 1; r <= n && r <= 100000; ++r) lua_rawgeti(L, -1, r), rows.push_back({std::to_string(r - 1), at_str(-1)}), lua_pop(L, 1);
            if (columns.empty()) columns = {"index", script::field_str(L, -2, "title", "value")};
        }
        lua_pop(L, 1);
    }
    std::string& tree = out->tree;
    if (kind == "tree") {
        // (A tree: {label =, children = {...}}, or a list of them.)
        struct Walk {
            static void at(lua_State* L, int depth, std::string& out, u32& lines) {
                if (!lua_istable(L, -1) || depth > 40 || ++lines > 5000 || !lua_checkstack(L, 4)) return;
                const std::string label = script::field_str(L, -1, "label");
                if (!label.empty()) out += std::string(static_cast<size_t>(depth) * 2, ' ') + "- " + label + "\n";
                const int kids = script::field(L, -1, "children");
                const bool list = label.empty() && kids != LUA_TTABLE;
                if (list) lua_pop(L, 1), lua_pushvalue(L, -1);
                if (lua_istable(L, -1)) {
                    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
                    for (lua_Integer i = 1; i <= n; ++i) {
                        lua_rawgeti(L, -1, i);
                        if (lua_type(L, -1) == LUA_TSTRING) out += std::string(static_cast<size_t>(depth + (label.empty() ? 0 : 1)) * 2, ' ') + "- " + std::string(script::str_at(L, -1)) + "\n";
                        else at(L, depth + (label.empty() ? 0 : 1), out, lines);
                        lua_pop(L, 1);
                    }
                }
                lua_pop(L, 1);
            }
        };
        u32 lines = 0;
        Walk::at(L, 0, tree, lines);
    }
    lua_pop(L, 1);
    return true;
}


// blit --remote-eval's Lua, answered as remote_answer() answers (app.cpp).
std::string App::remote_eval(const std::string& eval) {
    auto failed = [](const std::string& why) {
        json::Writer w;
        w.begin_object().member("ok", false).member("error", why).end_object();
        return w.out;
    };
    // (Lua, as init.lua runs: the socket is this account's alone, and
    // so is what it runs. "return " is tried first, so that an
    // expression gives its value.)
    if (!script_ensure()) return failed("Lua could not be started");
    if (script_waits()) return failed("the scripts are stopped at " + script_->held_at + " by the debugger");
    lua_State* L = script_->L;
    const int top = lua_gettop(L);
    std::string code = "return " + eval;
    if (luaL_loadbufferx(L, code.data(), code.size(), "=remote", "t") != LUA_OK) {
        lua_pop(L, 1);
        if (luaL_loadbufferx(L, eval.data(), eval.size(), "=remote", "t") != LUA_OK) {
            const std::string why = lua_tostring(L, -1) ? lua_tostring(L, -1) : "cannot load";
            lua_settop(L, top);
            return failed(why);
        }
    }
    const u64 said = script_->messages_said;
    if (!script_call(0, 1, "remote")) {
        const std::string why = script_ && script_->messages_said > said ? script_->messages.back() : std::string("error");
        if (script_ && script_->L) lua_settop(script_->L, top);
        return failed(why.substr(0, why.find("\nstack traceback:")));
    }
    json::Writer w;
    w.begin_object().member("ok", true).key("value");
    lua_json(L, -1, w);
    w.end_object();
    lua_settop(L, top);
    dirty_ = true;
    return w.out;
}

u64 lua_heap_bytes(lua_State* L) { return static_cast<u64>(lua_gc(L, LUA_GCCOUNT, 0)) * 1024; }

}  // namespace blit

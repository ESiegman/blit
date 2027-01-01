// blit.async, blit.http, blit.tcp and blit.fs.watch: Lua that waits for a
// timer, a program, a file, an event, a build or the network in
// straight-line code. A task (blit.async(fn)) is a coroutine: where it
// waits it yields, blit goes on, and what it waited for resumes it, on the
// main loop as every callback. The tasks themselves are in Lua (kAsync,
// below), over blit's own callbacks; what is here in C++ is what those
// lack: files watched (pathwatch.hpp), TCP (tcpclient.hpp), HTTP by curl
// (httpask.hpp), and whose each task is, so that a plugin's end with it.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include <cerrno>
#include <memory>

#include "appplugins.hpp"
#include "builds.hpp"
#include "fsio.hpp"
#include "httpask.hpp"
#include "netlog.hpp"
#include "pathwatch.hpp"
#include "tcpclient.hpp"
#include "wake.hpp"

namespace blit {

namespace {
struct AsyncLua;

struct WatchLive final : ScriptLive {
    static constexpr const char* kWhat = "blit.fs.watch";  // (Live::what: which kind this is)
    PathWatch watch;
    explicit WatchLive(PathWatchSpec spec) : watch(std::move(spec)) {}
    bool news() override { return watch.news(); }
};

struct TcpLive final : ScriptLive {
    static constexpr const char* kWhat = "blit.tcp";  // (Live::what: which kind this is)
    TcpClient tcp;
    TcpLive(std::string host, int port, int timeout_ms) : tcp(std::move(host), port, timeout_ms, [] { post_wake(Wake::kScript); }) {}
    bool news() override { return tcp.news(); }
};

// A request's body, in a file only this user can read, while curl runs.
struct BodyFile {
    std::string path;
    ~BodyFile() {
        if (!path.empty()) ::unlink(path.c_str());
    }
    bool write(std::string_view body, std::string* why) {
        const char* dir = std::getenv("TMPDIR");
        std::string name = std::string(dir && *dir ? dir : "/tmp") + "/blit-http-XXXXXX";
        const int fd = ::mkstemp(name.data());  // (made 0600)
        if (fd < 0) {
            *why = "cannot write " + name + ": " + errno_text(errno);
            return false;
        }
        path = name;
        bool ok = true;
        while (ok && !body.empty()) {
            const ssize_t n = ::write(fd, body.data(), body.size());
            if (n > 0) body.remove_prefix(static_cast<size_t>(n));
            else ok = n < 0 && errno == EINTR;
        }
        if (!ok) *why = "cannot write " + name + ": " + errno_text(errno);
        ::close(fd);
        return ok;
    }
};
}  // namespace

template <>
struct ScriptApi::Area<AsyncLua> : ScriptApi {
    // A task's coroutine; or, as _enter and _acting name the one before, its
    // address (only ever looked up in ScriptUi::tasks: it may have gone).
    static lua_State* co_at(lua_State* L, int i) {
        return lua_isthread(L, i) ? lua_tothread(L, i) : lua_islightuserdata(L, i) ? static_cast<lua_State*>(lua_touserdata(L, i)) : nullptr;
    }

    // ------------------------------------------------ tasks
    // _begun(co, fn, sliced) -> whose it is: a task's coroutine, before it
    // first runs. It is of the plugin its function is from, else of the
    // caller's. Sliced: it runs a slice at a time (ScriptUi::Slice), as do
    // the tasks it starts.
    static int task_begun(lua_State* L) {
        App::ScriptUi& s = ui(L);
        lua_State* co = co_at(L, 1);
        if (!co) return fail("blit.async: a coroutine is wanted");
        std::string who, project;
        lua_Debug at;
        who = owner(L);
        lua_pushvalue(L, 2);
        if (lua_isfunction(L, -1) && lua_getinfo(L, ">S", &at) && at.source && at.source[0] == '@') {
            project = s.project_of_source(at.source);
            if (!ScriptUi::is_setup(who)) who = s.owner_of_source(at.source);
            if (who.empty()) who = s.setup_of_source(at.source);
        } else {
            project = project_of(L);
        }
        lua_pushlstring(L, who.data(), who.size());
        s.tasks[co] = std::move(who);
        if (!project.empty()) s.task_projects[co] = std::move(project);
        if (lua_toboolean(L, 3) || (s.task && s.sliced.contains(s.task))) s.sliced[co] = {};
        return 1;
    }

    static int task_ended(lua_State* L) {
        App::ScriptUi& s = ui(L);
        lua_State* co = co_at(L, 1);
        s.tasks.erase(co);
        s.task_projects.erase(co);
        s.sliced.erase(co);
        if (s.task == co) s.task = nullptr;
        if (s.acting == co) s.acting = nullptr;
        return 0;
    }

    // _enter(co or nil), _acting(co or nil) -> the one before: the task
    // running now, and the one whose wait is being set up.
    static int swap_task(lua_State* L, lua_State** which) {
        lua_State* was = std::exchange(*which, co_at(L, 1));
        if (was) lua_pushlightuserdata(L, was);
        else lua_pushnil(L);
        return 1;
    }
    // (A sliced task's time is kept here: it is given a new slice when it is
    // resumed, named by its coroutine; not when a task it had resumed itself
    // is left again, and it is named by its address.)
    static int task_enter(lua_State* L) {
        App::ScriptUi& s = ui(L);
        if (s.sliced.empty()) return swap_task(L, &s.task);
        const u64 now = now_ns();
        if (const auto it = s.sliced.find(s.task); it != s.sliced.end()) it->second.used += now - it->second.from;
        const bool resumed = lua_isthread(L, 1);
        const int n = swap_task(L, &s.task);
        if (const auto it = s.sliced.find(s.task); it != s.sliced.end()) {
            constexpr u64 kFrameShare = 3'000'000, kLeast = 250'000;  // (what all of them may take of a frame, and one of them at least)
            it->second.from = now;
            if (resumed) it->second.until = now + std::max(kFrameShare / s.sliced.size(), kLeast);
        }
        return n;
    }
    static int task_acting(lua_State* L) { return swap_task(L, &ui(L).acting); }

    // _turn() -> which call into Lua this is, and whether it has used up its
    // time (what is left to do is then for another).
    static int task_turn(lua_State* L) {
        const App::ScriptUi& s = ui(L);
        lua_pushinteger(L, static_cast<lua_Integer>(s.calls));
        lua_pushboolean(L, s.deadline && now_ns() > s.deadline);
        return 2;
    }

    // _failed(co, error): a task ended with an error nobody waits to hear.
    static int task_failed(lua_State* L) {
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        lua_State* co = co_at(L, 1);
        const auto it = s.tasks.find(co);
        const std::string who = it == s.tasks.end() ? std::string() : it->second;
        std::string said = "a task: ";
        const char* msg = lua_tostring(L, 2);
        if (s.debug && co && co != L && !s.mem_refused && !(s.deadline && now_ns() > s.deadline)) s.debug->error(co, msg);
        if (std::exchange(s.mem_refused, false) && msg && std::string_view(msg).contains("not enough memory")) {
            said += "stopped: " + script::script_memory_said(s, who);
            a.notify(said, script::kError);
        } else {
            said += msg ? msg : "error";
            std::string detail;
            if (co && co != L) {
                luaL_traceback(L, co, said.c_str(), 0);
                detail = std::string(str_at(L, -1));
                lua_pop(L, 1);
            }
            a.notify(said, script::kError, detail);
        }
        u32 fails = 0;
        a.script_strike(false, fails, who, "a task");
        return 0;
    }

    // _answer(id, "done", values...), (id, "failed", why, trace), (id, "cancelled"):
    // what came of what blit asked a script for (App::script_ask).
    static int answer(lua_State* L) {
        App::ScriptUi& s = ui(L);
        i64 id = 0;
        if (!int_at(L, 1, &id)) return 0;
        const auto it = s.asks.find(static_cast<u64>(id));
        if (it == s.asks.end()) return 0;
        const auto done = std::move(it->second);
        s.asks.erase(it);
        ScriptAnswer a;
        a.id = static_cast<u64>(id);
        const std::string_view how = str_at(L, 2);
        a.how = how == "done" ? ScriptAnswer::kDone : how == "failed" ? ScriptAnswer::kFailed : ScriptAnswer::kCancelled;
        a.L = L;
        a.at = 3;
        a.n = std::max(0, lua_gettop(L) - 2);
        if (a.how == ScriptAnswer::kFailed) {
            a.why = std::string(str_at(L, 3));
            if (a.why.empty()) a.why = "error";
            a.trace = std::string(str_at(L, 4));
            s.mem_refused = false;
        }
        done(a);
        return 0;
    }

    static int now_ms(lua_State* L) {
        lua_pushinteger(L, static_cast<lua_Integer>(now_ns() / 1'000'000));
        return 1;
    }

    // ------------------------------------------------ files and folders
    // _watch(path, recursive, ready, quiet_ms, fn) -> its number
    static int watch(lua_State* L) {
        i64 quiet = 50;
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.fs.watch: a file or a folder is wanted");
        if (!opt_int(L, 4, 50, &quiet) || quiet < 0 || quiet > 3'600'000) return fail("blit.fs.watch: settle is milliseconds, a whole number");
        if (!live_room(L)) return fail("blit.fs.watch: %zu files, folders and connections are held already (stop some: watch:stop())", kMostLives);
        PathWatchSpec spec;
        spec.path = full_path(std::string(str_at(L, 1)));
        spec.recursive = lua_toboolean(L, 2);
        spec.ready = lua_toboolean(L, 3);
        spec.quiet_ms = static_cast<u32>(quiet);
        spec.notify = [] { post_wake(Wake::kScript); };
        return live_add(L, std::make_unique<WatchLive>(std::move(spec)), 5, WatchLive::kWhat);
    }

    // _changes(id) -> {{path =, type = "created" | "changed" | "deleted", dir = true}, ...}
    static int changes(lua_State* L) {
        WatchLive* w = live_at<WatchLive>(L, 1);
        const std::vector<FileChange> list = w ? w->watch.take() : std::vector<FileChange>();
        lua_createtable(L, static_cast<int>(list.size()), 0);
        for (size_t i = 0; i < list.size(); ++i) {
            lua_createtable(L, 0, 3);
            lua_pushlstring(L, list[i].path.data(), list[i].path.size());
            lua_setfield(L, -2, "path");
            lua_pushstring(L, list[i].type == FileChange::kCreated ? "created" : list[i].type == FileChange::kDeleted ? "deleted" : "changed");
            lua_setfield(L, -2, "type");
            if (list[i].dir) {
                lua_pushboolean(L, true);
                lua_setfield(L, -2, "dir");
            }
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    // ------------------------------------------------ TCP
    // _tcp(host, port, timeout_ms, fn) -> its number
    static int tcp(lua_State* L) {
        i64 port = 0, ms = 0;
        if (!is_str(L, 1) || str_at(L, 1).empty() || !int_at(L, 2, &port) || port < 1 || port > 65535) return fail("blit.tcp.connect: a host and a port (1 to 65535) are wanted");
        if (!opt_int(L, 3, 10'000, &ms) || ms < 1 || ms > 3'600'000) return fail("blit.tcp.connect: timeout is milliseconds, a whole number");
        const std::string end = std::string(str_at(L, 1)) + ":" + std::to_string(port);
        // (A debug server's or an instrument's port: what is sent there is for the hardware.)
        if (const std::string hw = hardware_port(static_cast<int>(port)); !hw.empty() && !app(L).hardware_armed("connect to " + end + ", " + hw))
            return fail("blit.tcp.connect: %s is where %s listens, and hardware is not armed for scripts (Arm hardware for scripts)", end.c_str(), hw.c_str());
        if (!live_room(L)) return fail("blit.tcp.connect: %zu files, folders and connections are held already (close some: conn:close())", kMostLives);
        net_log(asker(L, "connection"), end);
        return live_add(L, std::make_unique<TcpLive>(std::string(str_at(L, 1)), static_cast<int>(port), static_cast<int>(ms)), 4, TcpLive::kWhat);
    }
    static std::string asker(lua_State* L, const char* what) {
        const std::string who = owner(L);
        return (who.empty() ? std::string("a script's ") : ScriptUi::owner_said(who) + "'s ") + what;
    }

    // _tcp_take(id) -> what has come ("" nothing), "connecting" | "open" | "closed", why, bytes not sent yet
    static int tcp_take(lua_State* L) {
        TcpLive* t = live_at<TcpLive>(L, 1);
        TcpClient::Look l;
        if (t) l = t->tcp.take();
        else l.state = TcpClient::kClosed, l.why = "closed";
        lua_pushlstring(L, l.data.data(), l.data.size());
        lua_pushstring(L, l.state == TcpClient::kConnecting ? "connecting" : l.state == TcpClient::kOpen ? "open" : "closed");
        lua_pushlstring(L, l.why.data(), l.why.size());
        lua_pushinteger(L, static_cast<lua_Integer>(l.unsent));
        return 4;
    }

    static int tcp_send(lua_State* L) {
        if (TcpLive* t = live_at<TcpLive>(L, 1)) t->tcp.send(str_at(L, 2));
        return 0;
    }

    // ------------------------------------------------ HTTP
    // _http(method, url, opts, fn) -> a job's number: fn(answer), or fn(nil, why)
    static int http(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.http: an address is wanted");
        if (!lua_isnoneornil(L, 3) && !lua_istable(L, 3)) return fail("blit.http: the options are a table");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        HttpAsk ask;
        ask.method = std::string(str_at(L, 1));
        ask.url = std::string(str_at(L, 2));
        ask.follow = field_bool(L, 3, "follow", true);
        ask.timeout_ms = field_int(L, 3, "timeout", ask.timeout_ms);
        if (ask.timeout_ms < 1) return fail("blit.http: timeout is milliseconds, a whole number");
        const i64 most = field_int(L, 3, "max_bytes", static_cast<i64>(ask.most));
        if (most < 1 || most > (48 << 20)) return fail("blit.http: max_bytes is from 1 to %d (48 MB)", 48 << 20);  // (a job's output is kept to 64 MB)
        ask.most = static_cast<u64>(most);
        if (field(L, 3, "headers") == LUA_TTABLE) {
            lua_pushnil(L);
            while (lua_next(L, -2)) {
                if (lua_type(L, -2) != LUA_TSTRING || (lua_type(L, -1) != LUA_TSTRING && lua_type(L, -1) != LUA_TNUMBER)) return fail("blit.http: headers are a table of names and their text");
                lua_pushvalue(L, -1);  // (a copy: tolstring on a number in place would upset lua_next)
                ask.headers.emplace_back(std::string(str_at(L, -3)), std::string(str_at(L, -1)));
                lua_pop(L, 2);
            }
            std::ranges::sort(ask.headers);  // (a table has no order: the same each time)
        }
        lua_pop(L, 1);
        std::string body;
        if (field(L, 3, "json") != LUA_TNIL) {
            if (!json_of(L, -1, body)) return fail("blit.http: json has something in it that JSON cannot say (a function, a table with mixed keys)");
            ask.has_body = true;
            if (std::ranges::none_of(ask.headers, [](const auto& h) { return script::same_word(h.first, "content-type"); })) ask.headers.emplace_back("Content-Type", "application/json");
        }
        lua_pop(L, 1);
        if (const int type = field(L, 3, "body"); type == LUA_TSTRING) body = std::string(str_at(L, -1)), ask.has_body = true;
        else if (type != LUA_TNIL) return fail("blit.http: body is text (json takes a table)");
        lua_pop(L, 1);
        if (const std::string wrong = http_ask_wrong(ask); !wrong.empty()) return fail("blit.http: %s", wrong.c_str());

        auto file = std::make_shared<BodyFile>();
        std::string why;
        if (ask.has_body && !file->write(body, &why)) return fail("blit.http: %s", why.c_str());
        net_log(asker(L, "request"), http_shown(ask.url));
        HttpCurl run = http_curl(ask, file->path, "blit/" + App::version());
        JobSpec spec;
        spec.argv = std::move(run.argv);
        spec.input = std::move(run.input);
        ScriptUi::JobCalls calls;
        calls.owner = owner(L);
        calls.program = "curl";
        calls.asked = a.user_asked_;
        calls.keep = file;
        calls.give = [ask](lua_State* S, const JobEvent& e) { return push_answer(S, http_answer(ask, e.code, e.out, e.err)); };
        lua_pushvalue(L, 4);
        calls.exit = luaL_ref(L, LUA_REGISTRYINDEX);
        const u64 id = programs(L).start(std::move(spec));
        s.job_calls[id] = std::move(calls);
        a.script_program(id, "curl " + fit_text(http_shown(ask.url), 60), {});
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    static int push_answer(lua_State* L, const HttpAnswer& r) {
        if (!r.status) {
            lua_pushnil(L);
            lua_pushlstring(L, r.why.data(), r.why.size());
            return 2;
        }
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, r.status);
        lua_setfield(L, -2, "status");
        lua_pushboolean(L, r.status >= 200 && r.status < 300);
        lua_setfield(L, -2, "ok");
        lua_pushlstring(L, r.url.data(), r.url.size());
        lua_setfield(L, -2, "url");
        lua_pushlstring(L, r.body.data(), r.body.size());
        lua_setfield(L, -2, "body");
        lua_createtable(L, 0, static_cast<int>(r.headers.size()));
        for (const auto& [name, value] : r.headers) {
            lua_pushlstring(L, value.data(), value.size());
            lua_setfield(L, -2, name.c_str());
        }
        lua_setfield(L, -2, "headers");
        return 1;
    }

    // _json(text) -> the value, or nil and why
    static int json_text(lua_State* L) {
        json::Doc doc;
        if (!doc.parse(std::string(str_at(L, 1)))) {
            lua_pushnil(L);
            lua_pushliteral(L, "not JSON");
            return 2;
        }
        push_json(L, doc.root());
        return 1;
    }

    // ------------------------------------------------ the Build tab
    // _build(name or nil) -> the name of the task that began, or nil: none did (blit has said why)
    static int build(lua_State* L) {
        if (!lua_isnoneornil(L, 1) && !is_str(L, 1)) return fail("blit.async.build: a task's name is wanted");
        if (!app(L).font_ && !app(L).opt_.headless) return lua_pushboolean(L, false), 1;  // (init.lua still runs: once the window is there)
        if (app(L).opt_.headless) return lua_pushnil(L), 1;
        App::ScriptUi& s = ui(L);
        const u64 had = s.builds_begun;
        const std::string name = is_str(L, 1) ? std::string(str_at(L, 1)) : std::string();
        if (!app(L).builds().build_run_named(name, true) || s.builds_begun == had) return lua_pushnil(L), 1;
        lua_pushlstring(L, s.build_begun.data(), s.build_begun.size());
        return 1;
    }
    static int build_stop(lua_State* L) {
        if (is_str(L, 1)) app(L).builds().build_stop_named(std::string(str_at(L, 1)));
        return 0;
    }
};

namespace {
using Api = ScriptApi::Area<AsyncLua>;
// (Only what the Lua below is made of: its own functions join them there.)
const luaL_Reg kAsync[] = {{"_begun", api<Api::task_begun>},   {"_ended", api<Api::task_ended>},   {"_enter", api<Api::task_enter>},
                           {"_acting", api<Api::task_acting>}, {"_turn", api<Api::task_turn>},     {"_failed", api<Api::task_failed>},
                           {"_now", api<Api::now_ms>},         {"_live_stop", api<Api::live_stop>}, {"_watch", api<Api::watch>},
                           {"_answer", api<Api::answer>},      {"_changes", api<Api::changes>},    {"_build", api<Api::build>},        {"_build_stop", api<Api::build_stop>},
                           {nullptr, nullptr}};
const luaL_Reg kHttp[] = {{"_ask", api<Api::http>}, {"_json", api<Api::json_text>}, {nullptr, nullptr}};
const luaL_Reg kTcp[] = {{"_connect", api<Api::tcp>}, {"_take", api<Api::tcp_take>}, {"_send", api<Api::tcp_send>}, {nullptr, nullptr}};

const LuaDocs kAsyncDocs{
    R"lua(Functions that wait in straight-line code ([Waiting without callbacks](plugins.md#waiting-without-callbacks)). What waits works only in a task, and with `timeout` gives nil and `"timed out"` when that passes first.)lua",
    {
        {"", "fun(fn: function, ...): blit.Task",
         "Runs a function as a task: one that can wait while blit carries on."},
        {"current", "fun(): blit.Task?",
         "The task running now."},
        {"sleep", "fun(ms: integer)",
         "Waits for a time to pass."},
        {"system", "fun(argv: string[], opts?: { cwd?: string, stdin?: string, env?: table<string, string>, host?: string, timeout?: integer }): { code: integer, stdout: string, stderr: string }?, string?",
         "Waits for a program to end, and gives what `blit.system` does."},
        {"file", "fun(path: string, opts?: { timeout?: integer, settle?: integer, change?: boolean }): string?, string?",
         "Waits for a file to be there and to have stopped changing for `settle` milliseconds (100), and gives its path. With `change` it waits for the next change to it."},
        {"event", "fun(names: string|string[], opts?: { pattern?: string, timeout?: integer }): table?, string?",
         "Waits for one of blit's events, and gives what its handler would be given."},
        {"build", "fun(name: string, opts?: { timeout?: integer }): { name: string, ok: boolean, status: integer }?, string?",
         "Runs a task of the Build tab and waits for it to end. nil and why when it did not start."},
        {"all", "fun(list: (blit.Task|fun(): any)[], opts?: { timeout?: integer }): any[]?, string?",
         "Waits for several tasks or functions at once, and gives what each gave, in the list's order. One that fails ends the functions' others."},
        {"wait", "fun(start: fun(done: fun(...)): fun()?, opts?: { timeout?: integer }): any",
         "Waits for anything that takes a function to call: `start(done)` sets it going, and what `done` is called with is given back. A function that `start` returns calls it off."},
    },
    R"lua(---@class blit.Task
---@field cancel fun(self): boolean Ends the task where it waits, and calls off what it waited for.
---@field state fun(self): "running"|"done"|"failed"|"cancelled" Says how the task stands.
---@field wait fun(self, opts?: { timeout?: integer }): any Waits for the task to end, and gives what it gave.
)lua"};
const LuaDocs kHttpDocs{
    "Requests to web servers, through `curl` ([Web pages](plugins.md#web-pages)). In a task they wait for the answer; with a function last they call it instead, and give a number that `blit.kill` stops.",
    {
        {"get", "fun(url: string, opts?: blit.HttpOptions, fn?: fun(r?: blit.HttpAnswer, why?: string)): blit.HttpAnswer?, string?",
         "Asks for a page: the answer, or nil and why there is none."},
        {"post", "fun(url: string, opts?: blit.HttpOptions, fn?: fun(r?: blit.HttpAnswer, why?: string)): blit.HttpAnswer?, string?",
         "Sends a `body`, or a value as `json`, and gives the answer."},
        {"request", "fun(method: string, url: string, opts?: blit.HttpOptions, fn?: fun(r?: blit.HttpAnswer, why?: string)): blit.HttpAnswer?, string?",
         "Makes a request with any method."},
    },
    R"lua(---@class blit.HttpOptions
---@field headers table<string, string>?
---@field body string?
---@field json any
---@field timeout integer?
---@field follow boolean?
---@field max_bytes integer?

---@class blit.HttpAnswer
---@field status integer
---@field ok boolean
---@field url string
---@field headers table<string, string>
---@field body string
---@field json fun(self): any The body read as JSON; nil and why when it is not.
)lua"};
const LuaDocs kTcpDocs{
    "TCP connections ([TCP connections](plugins.md#tcp-connections)).",
    {
        {"connect", "fun(host: string, port: integer, opts?: { timeout?: integer }, fn?: fun(conn?: blit.TcpConnection, why?: string)): blit.TcpConnection?, string?",
         "Connects, or gives nil and why. In a task it waits; with a function last, that is called with the connection."},
    },
    R"lua(---@class blit.TcpConnection
---@field read fun(self, what?: integer|"line"|"all", opts?: { timeout?: integer }): string?, string? Gives what has come, so many bytes, a line, or everything until the other end closes.
---@field write fun(self, bytes: string): boolean?, string? Sends bytes, and in a task waits until they have gone.
---@field close fun(self) Closes the connection.
)lua"};
}  // namespace

BLIT_LUA(async, 2800, kAsync, kAsyncDocs)
BLIT_LUA(http, 2900, kHttp, kHttpDocs)
BLIT_LUA(tcp, 3000, kTcp, kTcpDocs)

namespace script {

// The tasks, and what they wait for, in Lua: run with the table `blit`.
// (Its lines are left out of what it is compiled to, open_table: an error
// is said to be where the script called it.)
extern const char* const kAsyncLua = R"lua(
local blit = ...
local A, H, T = blit.async, blit.http, blit.tcp
local begun, ended, enter, acting, turn, failed, clock, answer = A._begun, A._ended, A._enter, A._acting, A._turn, A._failed, A._now, A._answer
local live_stop, watch_path, changes_of, build, build_stop = A._live_stop, A._watch, A._changes, A._build, A._build_stop
local http, json, tcp, tcp_take, tcp_send = H._ask, H._json, T._connect, T._take, T._send
local system, kill, on, off = blit.system, blit.kill, blit.on, blit.off
local defer, undefer = blit.defer, blit.stop
local running, yieldable, resume, status, close, create, yield =
  coroutine.running, coroutine.isyieldable, coroutine.resume, coroutine.status, coroutine.close, coroutine.create, coroutine.yield
local pack, unpack, pcall, error, type, tostring, traceback = table.pack, table.unpack, pcall, error, type, tostring, debug.traceback

local tasks = {}  -- by coroutine: every task that has not ended
local Task = { __name = "blit.Task" }
Task.__index = Task

-- ---------------------------------------------------------------- running them

-- A task's end told to those that wait for it.
local function finish(t, r)
  tasks[t.co] = nil
  if t.cancelled then t.is = "cancelled"
  elseif r[1] then t.is, t.out = "done", pack(unpack(r, 2, r.n))
  else
    t.is, t.why = "failed", r[2]
    if t.asked then t.trace = traceback(t.co, tostring(r[2])) end
    if not t.heard and #t.waiters == 0 then failed(t.co, r[2]) end
    pcall(close, t.co)  -- (its <close> variables)
  end
  ended(t.co)
  for l in pairs(t.opened or {}) do pcall(l.close, l) end  -- (the devices it had: blit.hardware's)
  local waiters = t.waiters
  t.waiters = {}
  for _, w in ipairs(waiters) do w(t) end
end

-- A task that is not running now, ended: what it waited for is called off,
-- and its <close> variables are closed.
local function shut(t)
  local w = t.w
  t.w = nil
  if w and not w.over then
    w.over = true
    if w.timer then undefer(w.timer) end
    if w.stop then pcall(w.stop) end
  end
  local outer = enter(t.co)
  local ok, why = close(t.co)
  enter(outer)
  if not ok then failed(t.co, why) end
  finish(t)
end

local go

local function step(t, ...)
  if status(t.co) ~= "suspended" then return end
  t.w = nil
  local was, outer = acting(nil), enter(t.co)
  local r = pack(resume(t.co, ...))
  enter(outer)
  acting(was)
  if status(t.co) ~= "suspended" then return finish(t, r) end
  if t.cancelled then return shut(t) end
  if not t.w then  -- (a yield of its own: on at the next turn)
    local w = {}
    w.timer = defer(0, function()
      if w.over then return end
      w.over = true
      go(t)
    end)
    t.w = w
  end
end

-- Tasks whose wait is over, run one after another: one that ends another's
-- wait does not run it inside itself. When the call has used up its time
-- the rest are for the next.
local ready, busy = {}, nil
local function run_ready()
  busy = turn()
  while ready[1] do
    local _, late = turn()
    if late then defer(0, run_ready) break end
    local r = table.remove(ready, 1)
    step(unpack(r, 1, r.n))
  end
  busy = nil
end
function go(t, ...)
  ready[#ready + 1] = pack(t, ...)
  if busy ~= turn() then run_ready() end  -- (busy from a call that was stopped: not busy)
end

-- ---------------------------------------------------------------- waiting

local function task_here(what, level)
  local t = tasks[running()]
  if not t then error(what .. ": only a task can wait: blit.async(function() ... end)", level + 1) end
  if t.starting then error(what .. ": the function given to blit.async.wait cannot wait itself", level + 1) end
  if not yieldable() then error(what .. ": a task cannot wait inside a function that Lua's library calls (a sort's, a gsub's) or a __close", level + 1) end
  return t
end

local function limit_of(what, opts, level)
  if opts == nil then return nil end
  if type(opts) ~= "table" then error(what .. ": the options are a table", level + 1) end
  local ms = opts.timeout
  if ms ~= nil and (math.type(ms) ~= "integer" or ms < 0) then error(what .. ": timeout is milliseconds, a whole number", level + 1) end
  return ms
end

-- The one way a task waits: start(done) sets something going that calls
-- done(...) once, and gives back a function that calls it off (or nothing).
-- Gives what done was given; nil and "timed out" after `limit` ms.
-- (Called last by each function that waits, so that level 3 is its caller.)
local function wait(what, start, limit)
  local t = task_here(what, 2)
  if t.cancelled then close() end
  local w, early = {}, nil
  local function done(...)
    if w.over then return end
    w.over = true
    if w.timer then undefer(w.timer) end
    if t.w == w then go(t, ...) else early = pack(...) end
  end
  t.starting = true
  local was = acting(t.co)
  local ok, stop = pcall(start, done)
  if ok and limit and not w.over then
    w.timer = defer(limit, function()
      if w.over then return end
      w.over = true
      if w.stop then pcall(w.stop) end
      go(t, nil, "timed out")
    end)
  end
  acting(was)
  t.starting = nil
  if not ok then
    w.over = true
    error(stop, 0)
  end
  if early then return unpack(early, 1, early.n) end
  w.stop = type(stop) == "function" and stop or nil
  t.w = w
  return yield()
end

-- ---------------------------------------------------------------- tasks

local function spawn(heard, fn, ...)
  local t = setmetatable({ co = create(fn), is = "running", waiters = {}, heard = heard }, Task)
  t.owner = begun(t.co, fn)
  tasks[t.co] = t
  go(t, ...)
  return t
end

-- What blit asks of a script (App::script_ask): fn(c), as a task that runs a
-- slice at a time. What comes of it goes to `answer`, by its number.
local asked = {}
function A._ask(id, fn, c)
  local t = setmetatable({ co = create(fn), is = "running", waiters = {}, heard = true, asked = true }, Task)
  t.owner = begun(t.co, fn, true)
  tasks[t.co], asked[id] = t, t
  t.waiters[1] = function()
    asked[id] = nil
    if t.is == "done" then answer(id, "done", unpack(t.out, 1, t.out.n))
    elseif t.is == "failed" then answer(id, "failed", tostring(t.why), t.trace)
    else answer(id, "cancelled") end
  end
  go(t, c)
end
function A._ask_stop(id)
  if asked[id] then asked[id]:cancel() end
end

setmetatable(A, { __call = function(_, fn, ...)
  if type(fn) ~= "function" then error("blit.async: a function is wanted", 2) end
  return spawn(false, fn, ...)
end })

-- The task running now (nil outside one).
function A.current() return tasks[running()] end

-- "running" (or waiting), "done", "failed" or "cancelled".
function Task:state() return self.is end

function Task:cancel()
  if self.is ~= "running" then return false end
  self.cancelled = true
  local st = status(self.co)
  if st == "suspended" then shut(self)
  elseif st == "running" then close() end  -- (itself: this does not come back)
  return true  -- (one that called what called this: at its next wait)
end

local function unlist(list, x)
  for i = #list, 1, -1 do if list[i] == x then table.remove(list, i) end end
end

-- What the task gave back; nil and why if it was cancelled or the time was
-- up first. Its error, if it failed, is raised here.
function Task:wait(opts)
  local limit = limit_of("task:wait", opts, 2)
  if self.is == "running" then
    if tasks[running()] == self then error("task:wait: a task cannot wait for itself", 2) end
    local _, late = wait("task:wait", function(done)
      local function over() done() end
      self.waiters[#self.waiters + 1] = over
      return function() unlist(self.waiters, over) end
    end, limit)
    if late then return nil, late end
  end
  if self.is == "failed" then error(self.why, 0) end
  if self.is == "cancelled" then return nil, "cancelled" end
  return unpack(self.out, 1, self.out.n)
end

-- Several at once: a list of functions (each run as a task) and tasks. A
-- list of what each gave (its first value). One that fails ends the
-- functions' others and its error is raised here.
function A.all(list, opts)
  local limit = limit_of("blit.async.all", opts, 2)
  if type(list) ~= "table" then error("blit.async.all: a list of functions and tasks is wanted", 2) end
  task_here("blit.async.all", 2)
  local all, own = {}, {}
  for i, x in ipairs(list) do
    if type(x) == "function" then
      own[#own + 1] = spawn(true, x)
      all[i] = own[#own]
    elseif getmetatable(x) == Task then all[i] = x
    else error("blit.async.all: a list of functions and tasks is wanted", 2) end
  end
  local look
  local function leave()
    for _, t in ipairs(all) do unlist(t.waiters, look) end
    for _, t in ipairs(own) do t:cancel() end
  end
  local bad, late = wait("blit.async.all", function(done)
    function look()
      local left = false
      for _, t in ipairs(all) do
        if t.is == "failed" then return done(t) end
        left = left or t.is == "running"
      end
      if not left then done() end
    end
    for _, t in ipairs(all) do if t.is == "running" then t.waiters[#t.waiters + 1] = look end end
    look()
    return leave
  end, limit)
  if late then return nil, late end
  if bad then
    leave()
    error(bad.why, 0)
  end
  local out = { n = #all }
  for i, t in ipairs(all) do if t.out then out[i] = t.out[1] end end
  return out
end

-- ---------------------------------------------------------------- what a task waits for

-- Anything that takes a function to call: start(done), and what it gives
-- back calls it off (see `wait`).
function A.wait(start, opts)
  local limit = limit_of("blit.async.wait", opts, 2)
  if type(start) ~= "function" then error("blit.async.wait: a function is wanted: function(done) ... end", 2) end
  return wait("blit.async.wait", start, limit)
end

function A.sleep(ms)
  if math.type(ms) ~= "integer" or ms < 0 then error("blit.async.sleep: milliseconds, a whole number, are wanted", 2) end
  return wait("blit.async.sleep", function(done)
    local id = defer(ms, function() done() end)
    return function() undefer(id) end
  end)
end

function A.system(argv, opts)
  local limit = limit_of("blit.async.system", opts, 2)
  if limit then  -- (the task's limit is the one that ends it: blit.system's own would answer as a program that ended)
    local o = {}
    for k, v in pairs(opts) do o[k] = v end
    o.timeout = nil
    opts = o
  end
  return wait("blit.async.system", function(done)
    local id = system(argv, opts, done)
    return function() kill(id) end
  end, limit)
end

function A.event(names, opts)
  local limit = limit_of("blit.async.event", opts, 2)
  if type(names) == "table" then names = table.concat(names, ",") end
  return wait("blit.async.event", function(done)
    local id = on(names, { once = true, pattern = opts and opts.pattern }, done)
    return function() off(id) end
  end, limit)
end

function A.build(name, opts)
  local limit = limit_of("blit.async.build", opts, 2)
  return wait("blit.async.build", function(done)
    local mine, id
    local function start()
      id = on("BuildDone", function(e)
        if e.match ~= mine then return end
        off(id)
        e.data.ok = e.data.status == 0 and not e.data.stopped
        done(e.data)
      end)
      mine = build(name)
      if mine then return end
      off(id)
      if mine == false then id = on("VimEnter", { once = true }, start)  -- (blit is starting: then)
      else done(nil, "it did not start") end
    end
    start()
    return function()
      off(id)
      if mine then build_stop(mine) end
    end
  end, limit)
end

-- ---------------------------------------------------------------- files and folders

local Watch = { __name = "blit.Watch" }
Watch.__index = Watch

function Watch:stop()
  live_stop(self.id)
  self.stopped = true
  if self.done then self.done(nil, "stopped") end
end
Watch.__close = Watch.stop
function Watch:__gc() if not self.fn then live_stop(self.id) end end

-- The changes since the last time, waited for if there are none yet.
function Watch:next(opts)
  local limit = limit_of("watch:next", opts, 2)
  if self.fn then error("watch:next: this one's changes go to the function it was given", 2) end
  if self.done then error("watch:next: another task waits for it", 2) end
  if #self.list > 0 then
    local list = self.list
    self.list = {}
    return list
  end
  if self.stopped then return nil, "stopped" end
  return wait("watch:next", function(done)
    self.done = function(...)
      self.done = nil
      done(...)
    end
    return function() self.done = nil end
  end, limit)
end

function blit.fs.watch(path, opts, fn)
  if type(opts) == "function" then opts, fn = nil, opts end
  if opts ~= nil and type(opts) ~= "table" then error("blit.fs.watch: the options are a table", 2) end
  if fn ~= nil and type(fn) ~= "function" then error("blit.fs.watch: a function is wanted", 2) end
  local w = setmetatable({ list = {}, fn = fn }, Watch)
  local weak, id = setmetatable({ w }, { __mode = "v" }), nil
  -- (With no function, one that nobody has any more is stopped when it is collected.)
  id = watch_path(path, opts and opts.recursive, false, opts and opts.settle, function()
    local list, self = changes_of(id), weak[1]
    if #list == 0 then return end
    if fn then return fn(list) end
    if not self then return end
    if self.done then return self.done(list) end
    if #self.list < 10000 then table.move(list, 1, #list, #self.list + 1, self.list) end
  end)
  w.id = id
  return w
end

function A.file(path, opts)
  local limit = limit_of("blit.async.file", opts, 2)
  local change = opts and opts.change
  return wait("blit.async.file", function(done)
    local id
    id = watch_path(path, false, not change, opts and opts.settle or 100, function()
      local list = changes_of(id)
      if #list == 0 then return end
      if change and list[#list].type == "deleted" then return end
      live_stop(id)
      done(path)
    end)
    return function() live_stop(id) end
  end, limit)
end

-- ---------------------------------------------------------------- HTTP

local Answer = { __name = "blit.HttpAnswer" }
Answer.__index = Answer
function Answer:json() return json(self.body) end

function H.request(method, url, opts, fn)
  if type(opts) == "function" then opts, fn = nil, opts end
  local function ask(done)
    return http(method, url, opts, function(r, why)
      if r then return done(setmetatable(r, Answer)) end
      done(nil, why)
    end)
  end
  if fn then return ask(fn) end
  return wait("blit.http", function(done)
    local id = ask(done)
    return function() kill(id) end
  end)
end
function H.get(url, opts, fn) return H.request("GET", url, opts, fn) end
function H.post(url, opts, fn) return H.request("POST", url, opts, fn) end

-- ---------------------------------------------------------------- TCP

local Conn = { __name = "blit.TcpConnection" }
Conn.__index = Conn

function Conn:close()
  live_stop(self.id)
  self.state, self.why = "closed", "closed"
  if self.reading then self.reading() end
  if self.writing then self.writing() end
end
Conn.__close = Conn.close
function Conn:__gc() live_stop(self.id) end

-- What has come, put after what was not read yet.
local function pull(c)
  if c.state == "closed" then return end
  local bytes
  bytes, c.state, c.why, c.unsent = tcp_take(c.id)
  if #bytes > 0 then
    c.parts[#c.parts + 1] = bytes
    c.have = c.have + #bytes
  end
  if c.state == "closed" then live_stop(c.id) end
end
local function whole(c)
  if #c.parts ~= 1 then c.parts = { table.concat(c.parts) } end
  return c.parts[1]
end
local function cut(c, n, skip)  -- the first n bytes, those after them up to skip left out
  local all = whole(c)
  c.parts = { all:sub((skip or n) + 1) }
  c.have = #c.parts[1]
  c.seen = 0
  return all:sub(1, n)
end

-- conn:read() what has come (at least a byte), conn:read(n) n bytes,
-- conn:read("line") a line without its end, conn:read("all") all until the
-- other end closes. nil and why: "closed", "timed out", or what went wrong.
function Conn:read(what, opts)
  if type(what) == "table" then what, opts = nil, what end
  local limit = limit_of("conn:read", opts, 2)
  if what ~= nil and what ~= "line" and what ~= "all" and (math.type(what) ~= "integer" or what < 0) then
    error('conn:read: nothing, a number of bytes, "line" or "all" is wanted', 2)
  end
  if self.reading then error("conn:read: another task is reading from it", 2) end
  task_here("conn:read", 2)
  local by = limit and clock() + limit
  while true do
    pull(self)
    if what == nil then
      if self.have > 0 then return cut(self, self.have) end
    elseif what == "line" then
      if self.have > self.seen then
        local at = whole(self):find("\n", self.seen + 1, true)
        if at then
          local line = cut(self, at - 1, at)
          return line:sub(-1) == "\r" and line:sub(1, -2) or line
        end
        self.seen = self.have
      end
    elseif what ~= "all" and self.have >= what then return cut(self, what) end
    if self.state == "closed" then
      -- (Closed in good order: what is left is the last line, or all of it.)
      if self.why == "closed" and (what == "all" or (what == "line" and self.have > 0)) then return cut(self, self.have) end
      return nil, self.why
    end
    local _, late = wait("conn:read", function(done)
      self.reading = function() done() end
      return function() self.reading = nil end
    end, by and math.max(0, by - clock()))
    self.reading = nil
    if late then return nil, late end
  end
end

-- Sent, in order; a task waits until it has all gone. true, or nil and why.
function Conn:write(bytes)
  if type(bytes) == "number" then bytes = tostring(bytes) end
  if type(bytes) ~= "string" then error("conn:write: text is wanted", 2) end
  if self.state == "closed" then return nil, self.why end
  tcp_send(self.id, bytes)
  if not tasks[running()] then return true end
  while true do
    pull(self)
    if self.state == "closed" then return nil, self.why end
    if self.unsent == 0 then return true end
    if self.writing then error("conn:write: another task is writing to it", 2) end
    wait("conn:write", function(done)
      self.writing = function() done() end
      return function() self.writing = nil end
    end)
    self.writing = nil
  end
end

function T.connect(host, port, opts, fn)
  if type(opts) == "function" then opts, fn = nil, opts end
  limit_of("blit.tcp.connect", opts, 2)
  local function dial(done)
    local c = setmetatable({ state = "connecting", parts = {}, have = 0, seen = 0, unsent = 0 }, Conn)
    local weak, id = setmetatable({ c }, { __mode = "v" }), nil
    id = tcp(host, port, opts and opts.timeout, function()
      if c then  -- (until it is open it is held here, then only by those who have it)
        pull(c)
        if c.state == "connecting" then return end
        local it = c
        c = nil
        if it.state == "closed" and it.have == 0 then return done(nil, it.why) end
        return done(it)
      end
      local it = weak[1]
      if not it then return end
      if it.reading then it.reading() end
      if it.writing then it.writing() end
    end)
    c.id = id
    return id
  end
  if fn then dial(fn) return end
  return wait("blit.tcp.connect", function(done)
    local id = dial(done)
    return function() live_stop(id) end
  end)
end

A._wait, A._here, A._limit = wait, task_here, limit_of  -- (for blit.hardware's, which takes them away)

-- ---------------------------------------------------------------- a plugin's end
-- Every task of a plugin's cancelled ("": init.lua's), or with no name every
-- task there is (blit.plugin.unload and the like: applua.cpp).
function A._cancel(who)
  local list = {}
  for _, t in pairs(tasks) do if who == nil or t.owner == who then list[#list + 1] = t end end
  for _, t in ipairs(list) do pcall(t.cancel, t) end
end
)lua";

}  // namespace script

}  // namespace blit

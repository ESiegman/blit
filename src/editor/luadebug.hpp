#pragma once
// A debugger for the Lua scripts blit runs itself (init.lua, plugins, a
// project's .blit/init.lua), for the Debug tab: it is asked and answers as a
// debug adapter does (the Debug Adapter Protocol), but in this process,
// where the scripts are. Dap::start_local gives it the requests.
//
// Scripts run on the main thread, inside whatever called them. One that
// stops at a line stops in Lua's hook, and LuaDebugHost::hold runs the
// window from there until the script goes on: the window lives, and what
// called the script still waits for it as it does for any other call.
//
//   lines        a breakpoint is put on the first line from its own that has
//                code (script_lines); its condition, its hits and its log
//                message are worked out here
//   steps        over, into and out of calls; out of a coroutine, to what
//                resumed it; a task's (blit.async) go on after its wait
//   errors       one that nothing in the script catches, where it was raised
//   the stack    the script's calls, then those of what resumed it; each
//                task that waits is a thread of its own
//   variables    locals, upvalues, globals; read as they are (none of a
//                metatable's functions is called), and set
//   evaluate     an expression or statements, with the frame's own names
//
// No App here: what it needs of blit is LuaDebugHost.
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "json.hpp"

struct lua_State;
struct lua_Debug;

namespace blit {

class LuaDebugHost {
public:
    virtual ~LuaDebugHost() = default;
    // A message to the Debug tab (an answer or an event, as JSON).
    virtual void tell(std::string message) = 0;
    // The file a chunk is from, by its name in Lua ("@init.lua"). "": none.
    virtual std::string file_of(const std::string& chunk) = 0;
    virtual bool read(const std::string& path, std::string* text) = 0;
    // Every state's hook, to be set again: armed() changed.
    virtual void hooks() = 0;
    // Whether a script can wait here; if not, why ("blit was drawing").
    virtual bool can_hold(std::string* why) = 0;
    // The window, run until let_go().
    virtual void hold() = 0;
    virtual void let_go() = 0;
    // init.lua and the plugins, run again once no script runs.
    virtual void run_again() = 0;
    // The tasks under way (blit.async), each with a name for its row.
    virtual std::vector<std::pair<lua_State*, std::string>> tasks() = 0;
    // lua_pcall, given only so long.
    virtual int call(lua_State* L, int nargs, int nres) = 0;
};

// The lines of a script that have code, in order. False: it does not
// compile, `err` says why. It is not run.
bool script_lines(const std::string& text, const std::string& name, std::vector<int>* lines, std::string* err);

class LuaDebugger {
public:
    explicit LuaDebugger(LuaDebugHost& host);
    ~LuaDebugger();
    LuaDebugger(const LuaDebugger&) = delete;
    LuaDebugger& operator=(const LuaDebugger&) = delete;

    // The scripts' state: a new one, or none (nullptr: before it is closed).
    void attach(lua_State* L);
    // A request of the Debug tab's.
    void serve(const json::Value& request);

    bool on() const;     // a session is under way
    bool armed() const;  // lines and calls are to be hooked too
    bool held() const;   // a script is stopped
    std::string held_at() const;  // where: "init.lua:12"

    // Lua's hook, for a line or a call.
    void hook(lua_State* L, lua_Debug* ar);
    // An error that nothing in the script catches, its calls still there.
    void error(lua_State* L, const char* message);
    // blit's own call into Lua is over: a step in it is too.
    void call_ended();
    // The script stopped now goes on, as by Continue.
    void go_on();
    // The script stopped now is made to end rather than go on (blit quits).
    void give_up();

private:
    struct State;
    std::unique_ptr<State> s_;
};

}  // namespace blit

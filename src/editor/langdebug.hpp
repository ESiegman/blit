#pragma once
// The debuggers of languages whose programs are run by another program:
// one entry each of script_debuggers(). An entry says which files are its
// own, how its debug adapter is started, how a second session is (for a
// process or a worker the program starts), and what a launch takes. The
// Debug tab (debugger.cpp) does the rest as it does for every debugger.
// Python's is not here: debugpy is in debugger.cpp, with what only it has.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ScriptLaunch {
    std::string program, dir;  // whole paths, as the machine it runs on has them
    std::string args;          // a JSON array
    bool terminal = false;     // its input and output in a terminal tab
    std::string runtime;       // what runs it, where the project has something of its own ("": the usual)
};

struct ScriptDebugger {
    const char* name;         // "js-debug": what debug.adapter calls it, the Debug tab says and an install is asked by
    const char* interpreter;  // what runs its programs: "node", as a script's #! line names it
    const char* comment;      // what starts a line comment
    bool (*own)(std::string_view path);  // whether a file is a program of its
    // Words in a program that reads what is typed to it.
    std::vector<std::string_view> reads;
    std::string (*adapter)();              // a shell line that starts it, debugger_missing's words said where it is not there
    std::string (*child)(i64 port);        // and one for a session beside the first ("blitChild": below)
    std::string (*launch)(const ScriptLaunch& l);  // the launch request's arguments
    std::string (*hits)(std::string_view typed);   // a hit count, as typed (3, ">= 3", "% 2"), as it takes one
    // The folder a program runs from: its project's ("" : no project here).
    std::string (*folder)(const std::string& program);
    // What the project has to run a program with, for ScriptLaunch::runtime.
    std::string (*runtime)(const std::string& program);
};

const std::vector<ScriptDebugger>& script_debuggers();
// The one named, or the one a program's file is for; null: neither.
const ScriptDebugger* script_debugger_named(std::string_view name);
const ScriptDebugger* script_debugger_for(std::string_view path);

// A session an adapter asks for beside its own is told to blit as the event
// "blitChild": {"request": "launch"|"attach", "configuration": {...},
// "port": where child() finds it}.

}  // namespace blit

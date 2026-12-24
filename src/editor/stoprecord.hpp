#pragma once
// A stop, written down: each thread's stack, the frames' variables and the
// registers, as a debugger gave them (through DAP, whichever it is), so that
// it can be looked at again where neither the program runs nor its board is
// (a debug bundle's: bundledap.hpp answers from it as a debugger would).
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class Debugger;

struct StopVar {
    std::string name, value, type;
    std::string expr;         // how it is named in an expression, where the debugger said
    i64 more = 0;             // members it has that were not written down (-1: some)
    std::vector<StopVar> in;  // its members
};
struct StopScope {
    std::string name, hint;  // (hint: DAP's presentationHint: "locals", "arguments", "registers")
    std::vector<StopVar> vars;
};
struct StopFrame {
    std::string name;
    std::string path;  // its source, as the debugger names it
    std::string file;  // and where that is in the bundle ("": it is not)
    u32 line = 0;      // from 1
    u64 ip = 0;
    std::vector<StopScope> scopes;
};
struct StopThread {
    i64 id = 0;
    std::string name;
    std::vector<StopFrame> frames;
    bool more = false;  // (its stack goes on past those)
};
struct StopRecord {
    std::string reason;     // "breakpoint", "exception"
    std::string exception;  // what it stopped at, in a line ("": nothing more)
    std::vector<std::string> details;  // an exception's lines, a board's fault report
    std::string debugger;
    i64 thread = 0;  // the one that stopped
    std::vector<StopThread> threads;
    bool cut = false;  // (it was too much, or took too long: not all of it is here)
};

std::string stop_json(const StopRecord& r);
bool stop_parse(std::string_view json, StopRecord* r);

// The stop a debugger is at, asked of it: all of the stopped thread, the top
// of the others'. `then` once it is all in, on the main thread; what the
// program does meanwhile (it goes on, it ends) cuts it short.
void stop_record(Debugger& dbg, StopRecord start, std::function<void(StopRecord)> then);

}  // namespace blit

#pragma once
// What the scripts were called for, and what each call cost: a row for each
// event (BufWritePost, CursorMoved...) with the functions that ran for it,
// where each is and how long it took, and a row for each call made for
// something else (a mapping, a timer, a command, a program's end). An event
// nothing handles has a row too. App adds to it while it is recorded
// (applua.cpp); scripttrace_text makes the Script events tab's text.
// No Lua here, nor App.
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "viewtext.hpp"

namespace blit {

class ScriptTrace {
public:
    static constexpr size_t kMost = 2000;  // rows (the oldest are let go)
    struct Hook {
        std::string path;   // the function's file, "" where it has none (a line typed at :lua)
        std::string place;  // and as it is said: "init.lua"
        u32 line = 0;       // where the function starts, from 1
        std::string owner;  // the plugin it is of ("": the user's own files)
        u64 ns = 0;         // in all, the time it was stopped by the debugger left out
        u32 failed = 0;     // how many times it failed
    };
    struct Row {
        u64 id = 0;
        i64 at = 0;          // when (the last time), ms since 1970
        std::string event;   // "BufWritePost", "mapping \\w"
        std::string about;   // the file or the name it was for
        u32 depth = 0;       // inside another's function: how deep
        u32 times = 1;       // the same again, one after another
        bool handled = true; // (false: an event nothing was called for)
        std::vector<Hook> hooks;
        u64 ns() const {
            u64 n = 0;
            for (const Hook& h : hooks) n += h.ns;
            return n;
        }
    };
    bool paused = false;
    u64 tab = 0;  // the tab it is shown in, whose own events are not recorded

    // An event begins; the calls until its end() are for it. One of the tab
    // `doc` that shows the trace is no row.
    void begin(std::string_view event, std::string_view about, i64 at, u64 doc = 0);
    void end();
    // A call is over: of the event under way that is `depth` calls deep, or
    // else a row of its own, `what` saying what for.
    void call(Hook hook, std::string_view what, i64 at);
    // A call begins (so that what is fired inside it is known to be).
    void enter() { ++calls_; }

    void clear();
    const std::deque<Row>& rows() const { return rows_; }
    u64 gen() const { return gen_; }    // counts up at each change
    u64 let_go() const { return let_go_; }  // rows there were before those kept

private:
    struct Open {
        u64 id = 0;      // its row (0: not recorded)
        u32 calls = 0;   // how deep it was fired
    };
    Row* find(u64 id);
    Row& add(std::string_view event, std::string_view about, i64 at);
    void fold();  // the newest row into the one before, where it is the same again
    std::deque<Row> rows_;
    std::vector<Open> open_;
    u32 calls_ = 0;
    u64 next_ = 1, gen_ = 0, let_go_ = 0;
};

// "12 ns", "3.4 µs", "120 µs", "1.24 ms", "2.10 s".
std::string trace_time(u64 ns);

// The Script events tab: line_hook has each line's row (its place in rows())
// and the hook of it that the line is (-1: the row's own line); {-1, -1}: none.
struct ScriptTraceLine {
    i64 row = -1, hook = -1;
};
void scripttrace_text(ViewText* out, std::vector<ScriptTraceLine>* lines, const ScriptTrace& trace, bool handled_only);

}  // namespace blit

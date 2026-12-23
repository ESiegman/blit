#pragma once
// The order a program's threads take its locks in, recorded while it runs
// under the debugger: breakpoints of blit's own on the functions that take
// and release locks, which say who called and go on. Two threads that take
// the same locks in opposite orders can each hold what the other waits for,
// whether or not they did this time: a cycle in who took what while holding
// what, with no lock they all held first (the Goodlock test).
//
// What there is to know of a system's locks and of a debugger is data here:
// lock_functions() (a function a row), the registers a processor passes the
// first arguments in (gdb's names for them; lldb has names of its own for
// any processor's), and what each debugger is told and says back. Text in,
// text out; the debugger is asked elsewhere (debugger.cpp).
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "json.hpp"

namespace blit {

enum class LockOp : u8 {
    kLock,       // waits for it, then holds it
    kShared,     // the same, with others that share it
    kTry,        // holds it if it was free, and does not wait
    kTryShared,
    kTimed,      // waits for it, though not for ever
    kUnlock,
    kWait,       // a condition's: lets go of it, waits, takes it again
    kDestroy,    // (another lock may be at its address after)
};
struct LockFunction {
    const char* name;
    LockOp op;
    int arg;  // which argument is the lock, from 0
};
std::span<const LockFunction> lock_functions();

struct LockFrame {
    std::string name, path;  // (path "": no source is known)
    u32 line = 0;
};
struct LockEvent {
    i64 thread = 0;
    LockOp op = LockOp::kLock;
    u64 lock = 0;
    std::string symbol;             // the lock's name, where it has one ("accounts")
    std::vector<LockFrame> frames;  // who called, innermost first
};

// What the debugger is given to begin recording, and to end it: commands for
// its console. gdb's says each event as a DAP event of its own (kLockEvent,
// its body for LockFeed::take_event); lldb's as lines of its console. The
// program not begun yet (launched): lldb's begin at its main, as each lock its
// system's libraries take before that would stop it too (macOS's take many).
// Begun without one (it has no main lldb knows): at its first stop,
// lock_enable_command.
inline constexpr const char* kLockEvent = "blitLock";
std::vector<std::string> lock_start_commands(bool gdb, bool launched);
std::string lock_enable_command();  // (lldb's)
std::vector<std::string> lock_stop_commands(bool gdb);

// One session's events, read from what its debugger says.
class LockFeed {
public:
    // gdb's event; false, and why, where it could not make sense of the program's.
    bool take_event(const json::Value& body, LockEvent* out, std::string* why);
    // lldb's console output, in pieces as it comes: its lines of ours taken
    // out of it, the rest left in *text; the events they make up.
    std::vector<LockEvent> take_console(std::string* text);
    // The last one, which nothing after it has ended (the program stopped or ended).
    std::optional<LockEvent> last();

private:
    bool line(std::string_view l, std::vector<LockEvent>* out);
    std::map<i64, std::vector<LockFrame>> stacks_;  // (gdb says each stack once)
    std::map<u64, std::string> symbols_;
    enum Next : u8 { kAny, kRegister, kThread, kFrames, kEnabled } next_ = kAny;
    std::optional<LockEvent> open_;
    std::string partial_;
};

// All that was recorded, kept small: each stack and lock once.
class LockRecord {
public:
    static constexpr size_t kMost = 400'000;  // events; no more are kept then (full())
    void add(const LockEvent& e);
    size_t size() const { return events_.size(); }
    bool full() const { return events_.size() >= kMost; }

    struct Lock {
        u64 address = 0;
        std::string symbol;
        u32 again = 0;  // (the how-manieth lock at that address, from 0)
    };
    struct Event {
        i64 thread;
        LockOp op;
        u32 lock, stack;
    };
    const std::vector<Lock>& locks() const { return locks_; }
    const std::vector<Event>& events() const { return events_; }
    const std::vector<std::vector<LockFrame>>& stacks() const { return stacks_; }

private:
    std::vector<Lock> locks_;
    std::vector<Event> events_;
    std::vector<std::vector<LockFrame>> stacks_;
    std::map<std::string, u32> stack_of_;
    std::map<u64, u32> at_;  // (address: the lock there now)
};

struct LockOrder {
    // A lock taken while others were held.
    struct Edge {
        u32 from = 0, to = 0;  // held, then taken
        i64 thread = 0;
        bool from_shared = false, to_shared = false;
        std::vector<std::pair<u32, bool>> held;  // every lock held then (and whether shared), `from` among them
        u32 from_stack = 0, to_stack = 0;        // where each was taken
        u64 count = 0;
        size_t last = 0;  // its last event
    };
    std::vector<Edge> edges;
    // Edges that make a deadlock possible, the first's lock taken last by
    // the last; `now`: each of its threads waits there and has done nothing since.
    struct Cycle {
        std::vector<size_t> edges;
        bool now = false;
    };
    std::vector<Cycle> cycles;
    struct Use {
        u64 taken = 0;
        std::vector<i64> threads;
        u32 stack = 0;         // where it was first taken
        bool library = false;  // only ever taken inside a library's own functions
    };
    std::vector<Use> uses;  // (a lock each)
    // What each thread took, in order: the locks held as it took each one
    // that made a chain longer than any it went on to, each chain once.
    struct Chain {
        i64 thread = 0;
        std::vector<u32> locks;
        u32 stack = 0;  // where the last was taken
        u64 count = 0;
    };
    std::vector<Chain> chains;
};
LockOrder lock_order(const LockRecord& r);

// The frame of a stack that is the program's own (past the lock's own
// functions and the C++ library's), or -1.
int lock_place(const std::vector<LockFrame>& stack);

// The "Lock order" page. `state`: what more is to be said of it now ("" none).
std::string lock_markdown(const LockRecord& r, const LockOrder& o, const std::string& root, const std::string& state);

}  // namespace blit

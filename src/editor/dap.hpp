#pragma once
// A debugger, through the Debug Adapter Protocol: the adapter (lldb-dap,
// gdb's own, debugpy) runs as a program of its own, here or on another
// machine through blit's agent, and blit and it exchange JSON messages
// framed as a language server's are ("Content-Length: n", a blank line, the
// message). appdebug.cpp is what the editor does with it.
//
// The adapter is read on a thread of the client's own; what it says is
// queued, and poll() (on the main thread) runs the answers' callbacks and
// hands back the events. Nothing on the main thread waits for it: what it
// does not take at once is written by that thread as it takes it; on
// another machine it is started on that thread (the connection waited for,
// the adapter started there), and it is let go of on a thread of its own.
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "json.hpp"

namespace blit {

class Dap {
public:
    struct Message {
        std::string type;      // "response", "event", or "request" (the adapter asking blit)
        std::string name;      // the command or the event
        i64 seq = 0, request_seq = 0;
        bool success = true;
        std::string message;   // why a request failed (its message, else its body.error's format filled in; one whose answer was not JSON: so said)
        std::shared_ptr<json::Doc> doc;
        json::Value body() const { return doc ? doc->root()["body"] : json::Value(); }
    };
    using Done = std::function<void(const Message&)>;

    Dap() = default;
    ~Dap();  // (stop(): nothing here waits)
    Dap(const Dap&) = delete;
    Dap& operator=(const Dap&) = delete;

    // The adapter: argv, run in `dir`. Here it is started now. On another
    // machine (ssh://host/path) the connection is waited for and the adapter
    // started there on the reader's thread: requests made meanwhile are sent
    // once it has started, and one that cannot be started has ended(), with
    // errors() saying why.
    // (`env`, "NAME=value", added to its environment here: a token's, never on its command line.)
    bool start(const std::vector<std::string>& argv, const std::string& dir, std::function<void()> notify, std::string* err, const std::vector<std::string>& env = {});
    // An adapter that is part of blit (the scripts' debugger: luadebug.hpp):
    // each request is given to `serve` as it is made, on this thread. What
    // comes back takes the adapter's messages, each a JSON object's text (once
    // the session is over it drops them); notify is called at each.
    std::function<void(std::string)> start_local(std::function<void(const json::Value&)> serve, std::function<void()> notify);
    // A request; `done` runs (in poll) with its answer. Its arguments are a JSON object's text.
    i64 request(std::string_view command, std::string_view arguments = "{}", Done done = {});
    // An answer to a request of the adapter's.
    void respond(const Message& to, bool success, std::string_view body = "{}");
    // The answers' callbacks run; the events are handed back.
    std::vector<Message> poll();
    bool ended() const;
    bool answered() const { return waiting_.empty(); }  // every request sent has its answer
    std::string errors() const;  // the last of what the adapter wrote as errors
    // What went each way, the last 2,000 messages (each cut short at 400
    // characters), oldest first: the debugger's log tab. And how many there
    // have been (it changes when one is added).
    const std::deque<std::string>& log() const { return log_; }
    u64 log_count() const { return log_count_; }
    // Each request still unanswered (but a pause or an ending) asked to be
    // given up (DAP's cancel, for an adapter that supportsCancelRequest): how many.
    size_t cancel_open();
    size_t open_count() const { return open_.size(); }
    // Requests not answered after a while (a hung stackTrace, variables or
    // evaluate): with a deadline set, the client is woken (notify) that long
    // after each is sent, and overdue() names the oldest such request
    // unanswered that long (not a pause, a step or an ending's, which are
    // waited for otherwise). False: none.
    void set_deadline(u64 ns) { deadline_ns_ = ns; }
    void deadlines_from_now();  // (those unanswered counted from now: the program has stopped, and they are answered now)
    bool overdue(std::string* command, i64* seq);
    // The adapter is let go of, on a thread of its own that holds what it
    // needs (the main thread waits for none of it): given up to grace_ms first
    // to end of itself (after a disconnect, so that it can let go of the
    // program it ran), then told to end (SIGTERM) and given up to ending_ms
    // to go, then killed, and reaped. Nothing more is sent. What it gives
    // back is true once it has been reaped (a board's gdb server, which it
    // ends and waits for, is gone with it: the next may have the probe).
    // `after`, if given, is run on that thread once it has been reaped.
    std::shared_ptr<const std::atomic<bool>> stop(int grace_ms = 0, int ending_ms = 500, std::function<void()> after = {});

    struct Link;  // (dap.cpp: the adapter's pipes and process, and the thread reading it)

private:
    std::shared_ptr<Link> link_;
    std::vector<std::pair<i64, Done>> waiting_;  // (main thread only)
    struct Open {
        i64 seq = 0;
        std::string command;
        u64 sent_ns = 0;  // (a steady clock's)
    };
    std::vector<Open> open_;  // every request unanswered, its command and when it was sent
    u64 deadline_ns_ = 0;
    void wake_for(const Open& o);
    std::deque<std::string> log_;
    u64 log_count_ = 0;
    void log_line(std::string line);
    i64 seq_ = 1;
};

}  // namespace blit

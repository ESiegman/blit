#pragma once
// A program blit talks with for as long as it lasts (a notebook's kernel, a
// debug adapter, a Tcl shell), here or on another machine through its agent:
// its pipes, what is written to it, what it says, and its end. One for all
// of them, so that each has only its own words to read (`Ears::out`).
//
//   - Writing never waits: what the program does not take at once (all of
//     it, until it has started) waits here and is written as it takes it.
//   - read() is called on a thread of the owner's: it gives what comes, and
//     comes back when the program closes its output or a stop is asked for,
//     at once either way.
//   - end() has it ended whatever it takes, and waited for.
//
// Several threads may use it at once: one starts it and reads, others write
// and signal. The owner's shared state keeps it alive for them. POSIX only.
#include <sys/types.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "process.hpp"
#include "remote.hpp"

namespace blit {

class ChildLink {
public:
    ChildLink();
    ~ChildLink();
    ChildLink(const ChildLink&) = delete;
    ChildLink& operator=(const ChildLink&) = delete;

    // Started here: `spec` as it is, but all three of its streams are pipes.
    bool start(ProcessSpec spec, std::string* why);
    // On another machine, over a connection that is up; `how` as Remote::spawn has it.
    bool start(std::shared_ptr<Remote> conn, const std::vector<std::string>& argv, const std::string& cwd, RemoteProc how, std::string* why);
    // The same from the machine's folder on ("ssh://lab/work"): its
    // connection is waited for, as a worker may. False with why in errors()
    // ("cannot start `what` there: ..."), or with nothing said if `stop` was asked for.
    bool start_there(const std::string& dir, const std::vector<std::string>& argv, RemoteProc how, const std::string& what, const std::stop_token& stop);
    // One that runs already, reached through a socket (both ways).
    void join(int fd);
    // Started, or joined, and not shut yet.
    bool open() const;

    void write(std::string_view bytes);
    // No more is written: its input closed once it has what waits (`now`: at once).
    void close_in(bool now = false);
    // What waits written, for at most `ms`.
    void drain(int ms);

    struct Ears {
        std::function<bool(std::string_view bytes)> out;  // false: no more is to be read
        std::function<void(std::string_view bytes)> err;  // (none: the last 4 KB kept, errors())
        std::function<int()> due;                         // asked before each wait: the most it may take, in ms (-1, or none: as long as it does)
    };
    void read(const std::stop_token& stop, const Ears& ears);
    void wake();  // read() looks around again (`due`)

    void kill(int sig);  // (here to its whole group, if it has one)
    void busy();         // Remote::busy, for one there
    pid_t pid() const;   // here; -1 there, or none
    // Its exit status, as process_wait gives it; kept, once it has ended.
    int wait(int ms);
    // Whether the connection went, and the program's end with it.
    bool lost();
    // As process_end has it; what it still says is read by nobody.
    int end(int asked_ms, int alone_ms = 0);
    // Its pipes closed. (Not while read() runs.) It can be started again.
    void shut();

    std::string errors() const;
    void add_error(std::string_view text);
    void set_errors(std::string text);

private:
    void begin(int in, int out, int err);
    void write_waiting();  // (write_mu_ held)

    int wake_[2] = {-1, -1};
    int out_ = -1, err_ = -1;  // (the reader's)

    mutable std::mutex write_mu_;
    int in_ = -1;
    bool up_ = false, closing_ = false, gone_ = false;
    std::string waiting_;
    size_t written_ = 0;  // (of waiting_)

    mutable std::mutex mu_;
    Process here_;  // (its pid and group only)
    std::shared_ptr<Remote> conn_;
    u32 there_ = 0;
    std::string errors_;

    std::mutex wait_mu_;  // (one waits at a time: the first to see it end keeps how)
    std::atomic<int> code_{kProcessRunning};
};

}  // namespace blit

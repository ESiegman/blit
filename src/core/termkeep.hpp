#pragma once
// Terminals that outlive blit: each kept one's program runs under a small
// helper of its own, blit itself started as `blit --keep-terminal`, in a
// session of its own, so that blit quitting, crashing or being replaced by
// an update does not touch it. The keeper has the pseudo-terminal: it reads
// what the program writes, holds the latest of it (keptoutput.hpp) and
// passes it on to the blit that has joined it, over a pipe; what is typed
// blit writes to the terminal itself, whose descriptor the keeper gives it.
// While no blit has it, the program goes on writing to its keeper. The
// keeper ends with its program (a shell's at once; one that failed, or a
// command, once a blit has seen how it went), when a blit ends it, or once
// it has been idle, with no blit, for the time blit gave it.
//
// A keeper is found by its socket, named for it, in a folder only this
// account can enter (kept_dir). What is said over it is a message at a
// time, and each a list of named fields, so that a blit and a keeper of
// different versions understand each other: what one does not know of, it
// leaves. Nothing of what a terminal showed is written to a file.
#include <sys/types.h>

#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "keptoutput.hpp"

namespace blit {

// What a kept terminal runs, where, and what it is called.
struct KeepSpec {
    std::vector<std::string> argv, env;  // (env: added to blit's own, "NAME=value")
    std::string cwd;
    u32 cols = 80, rows = 24;
    std::string command;  // a command's (a build's): as it was asked for; "": a shell
    std::string title;    // the command's tab's name
    std::string root;     // the folder open in the window it is in ("": none): where it is joined again
    u64 idle_s = 0;       // how long it may be idle with no blit before it ends (0: for ever)
};

// A kept terminal, as its keeper has it now.
struct KeptInfo {
    std::string id;
    std::string command, title, cwd, root;
    i64 pid = 0, keeper = 0;  // its program's process, and its keeper's
    i64 front = 0;            // the program in front of its shell (0: none, it is at its prompt)
    i64 started = 0;          // when it started (seconds since 1970)
    u64 ran_ms = 0;           // how long it has run (ran, if it has ended)
    u64 quiet_s = 0;          // how long since it last wrote anything, or a blit let go of it
    u64 idle_s = 0;           // (as in KeepSpec)
    bool joined = false;      // a blit has it
    bool ended = false;       // its program has ended,
    int status = 0;           // with this
    bool shell() const { return command.empty(); }
    bool working() const { return !ended && (!shell() || front > 0); }
};

// The keepers' sockets are here ("": no such folder can be made).
std::string kept_dir();
// Every kept terminal there is, the oldest first: each asked, for `ms` at
// most. (One whose keeper has gone without tidying up is tidied up.)
std::vector<KeptInfo> kept_list(int ms = 250);
// One ended, whoever has it: hung up on, and killed if it has not gone in a moment.
bool kept_end(const std::string& id);

// A kept terminal started: `program` is blit's own. Its number, or "" and why.
std::string kept_start(const std::string& program, const KeepSpec& spec, std::string* why);

// A blit's hold of one. Let go of (destroyed), its program goes on.
class KeptLink {
public:
    // Joined (null, and why: it has gone, or another blit has it).
    static std::shared_ptr<KeptLink> join(const std::string& id, std::string* why);
    ~KeptLink();
    KeptLink(const KeptLink&) = delete;
    KeptLink& operator=(const KeptLink&) = delete;

    const KeptInfo& info() const { return info_; }  // (as it was when joined)
    // Its terminal, to write to and to ask of, and the pipe what its program
    // writes comes by, which closes at its end: both the caller's to close,
    // neither waits.
    int tty() const { return tty_; }
    int out() const { return out_; }
    // What it wrote before, a piece at a time: to be read whole first
    // (false: that was all).
    bool past(KeptPiece* p);
    void resize(u32 cols, u32 rows, u32 width_px, u32 height_px);
    // The folder it belongs to now, and how long it may be idle (said only when either is new).
    void belongs(const std::string& root, u64 idle_s);
    void end(bool hard);
    // Its pipe has closed: its program's exit status (128 and the signal
    // that ended it), waited for; -2 if stopped first, -1 if the keeper has
    // gone and cannot say (its terminal, then, may still have the program).
    int wait_end(std::stop_token stop);

private:
    KeptLink() = default;
    void say(u8 type, std::string_view body);
    int fd_ = -1, tty_ = -1, out_ = -1;
    KeptInfo info_;
    std::mutex mu_;  // (what is said to it: from the main thread and the reader's)
    std::string root_;
    u64 idle_s_ = 0;
};

// `blit --keep-terminal`: the keeper, its KeepSpec on its input.
int keep_terminal_main();

}  // namespace blit

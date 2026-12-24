#pragma once

// One blit takes the files: `blit file` run while a blit of the same
// program is up hands the file to it through a socket and goes, so the file
// opens as a tab in the window already there. `blit -w file` waits until
// its tabs are closed (for git's editor). Each program file has its own
// socket, so a build being worked on never hands its files to the blit in
// Applications (POSIX only).

#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "common.hpp"

namespace blit {

struct OpenAsk {
    std::string path;  // made whole (from the asker's folder), or ssh://host/path
    u64 line = 0;      // from 1; 0: none given
    u64 col = 0;       // from 1; 0: none given
};

struct InstanceAsk {
    std::vector<OpenAsk> files;  // none: just come to the front
    bool wait = false;           // tell the asker when all of them have been closed
    int fd = -1;                 // the asker's connection, while it waits (the server's side)
    std::function<void()> done;  // in place of an answer on fd: EDITOR in a terminal on another machine (kEdit)
    u64 term = 0;                // the terminal that had the keyboard when it came: given it back once the files are closed
    // A script's ask (blit --remote-command, --remote-eval, --remote-query):
    // answered on fd with a line of JSON, nothing opened.
    bool remote = false;
    std::string command;  // a command of the command search's, by its name, or an Ex command (":w")
    std::string eval;     // Lua, run as init.lua's is; what it returns comes back
    std::string query;    // "state": the open files, the cursor, what is working
    // Text for a new tab of its own, not saved anywhere (`cmd | blit -`).
    bool has_text = false;
    std::string text;
    u64 focus_doc = 0;    // (a notification of the system's clicked: this tab brought to the front)
    // blit --diff A B [NAME], blit --merge LOCAL REMOTE BASE MERGED (git's
    // difftool and mergetool): "diff" or "merge", the files being `files`'
    // paths; the asker waits until the tab it makes is closed.
    std::string compare;
    u64 wait_doc = 0;     // (the server's side: that tab)
    // A line for the notes' Inbox.md (notefiles.hpp's note_captured), asked
    // of the Notes window: answered on fd "ok", or "failed WHY".
    std::string capture;
    std::string capture_in;  // (the note it is for instead, from the notes folder: a passage of a PDF's, a comment's text)
};

// Where a running blit of this program listens; with `notes`, where its
// Notes window for that folder does (`blit --notes`: a window of its own
// for each folder, whichever way it is opened).
std::string instance_socket(const std::string& notes = {});

// Hands the files to a running blit of this program, and waits for it to
// take them (and with wait, for their tabs to close; `taken` is called when
// it has them, with its process id, 0 not known). 0 when it took them, 1
// when it went away first, -1 when none is running (start one).
int instance_hand_over(const InstanceAsk& ask, void (*taken)(int pid) = nullptr, const std::string& socket = instance_socket());
// The window of the blit that took them brought to the front by the system
// (`taken`: a Mac lets no program raise itself; elsewhere it does so on its
// own).
void instance_front(int pid);
// A script's ask (InstanceAsk::remote), or a line captured: its answer, a
// line of JSON or "ok". False when no blit of this program is running (or
// it would not answer; within `ms`, 0 no limit).
bool instance_remote(const InstanceAsk& ask, std::string* reply, const std::string& socket = instance_socket(), int ms = 0);

// The running blit's side: a thread that takes the asks and passes each to
// `got` (which is called on that thread; the main thread opens the files).
class InstanceServer {
public:
    InstanceServer() = default;
    InstanceServer(const InstanceServer&) = delete;
    InstanceServer& operator=(const InstanceServer&) = delete;
    ~InstanceServer() { stop(); }

    // False when another blit of this program is listening already, or the
    // socket cannot be made.
    bool start(std::function<void(InstanceAsk)> got, const std::string& socket = instance_socket());
    void stop();
    // The answer to an ask that waited (or whose files did not open), and
    // the end of its connection.
    static void answer(int fd, const char* what);

private:
    int fd_ = -1;
    int wake_[2] = {-1, -1};
    std::string path_;
    std::jthread thread_;
};

}  // namespace blit

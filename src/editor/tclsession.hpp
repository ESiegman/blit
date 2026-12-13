#pragma once
// A Tcl engine session (native-fpga.md 8.1): one program kept running per
// project and tool (`vivado -mode tcl`, `yosys -C`, Radiant's `radiantc`,
// `tclsh`), here or on another machine through blit's agent, on pipes, so
// that what it has open (a checkpoint, a design) stays open between
// commands. Each command blit sends is framed: its text is set to a
// variable in a Tcl string (so that its braces need not balance), run at
// the top level under catch, and marks printed before, between and after
// (\001B<id>, \001R<id> or \001E<id>, \001Z<id>), so that what it printed
// is told from what it came to, and a failure from a result; what the
// program says between commands (Vivado's INFO lines, its prompt) is text
// of its own.
//
// It is read on a thread of its own, which queues what it says and tells
// whoever started it (notify); poll() on the main thread takes it. Nothing
// on the main thread waits for it. Ending it closes its input (the program
// ends with it) and kills it if it lingers, on a thread of its own.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// What the session says, a piece at a time.
struct TclEvent {
    enum Kind : u8 { kText, kAnswer, kEnded, kLine } kind = kText;
    u64 id = 0;            // kAnswer, kLine: the command's (as send() gave it)
    bool ok = false;       // kAnswer: it ran with no error
    std::string output;    // kAnswer: what it printed while it ran
    std::string result;    // kAnswer: what it came to (or its error's message)
    std::string text;      // kText: a line said between commands; kEnded: why, if it was not asked to; kLine: a line the command printed, as it came (its output has it too)
};

// The framing, apart from the program: a command as the Tcl text sent for
// it, and the lines that come back read into events (for the tests too).
std::string tcl_frame(u64 id, std::string_view command);
class TclFrames {
public:
    // A line the program wrote (its newline gone): an event when one is complete.
    void line(std::string_view l, std::vector<TclEvent>* out);

private:
    enum : u8 { kOutside, kOutput, kResult } at_ = kOutside;
    TclEvent cur_;
};

// A Tcl string's text as a word Tcl reads back as it was: in double quotes,
// with what would be substituted escaped.
std::string tcl_quote(std::string_view s);

// A Tcl list's elements, as Tcl splits it (braces and quotes taken off).
std::vector<std::string> tcl_list(std::string_view s);

class TclSession {
public:
    TclSession() = default;
    ~TclSession();  // (stop())
    TclSession(const TclSession&) = delete;
    TclSession& operator=(const TclSession&) = delete;

    // The program, run in `dir` (on another machine, ssh://host/path: started
    // there on the reader's thread; commands sent meanwhile go once it has).
    bool start(const std::vector<std::string>& argv, const std::string& dir, std::function<void()> notify, std::string* err);
    // A command run, once those before it have: its id, for its answer.
    u64 send(std::string_view command);
    std::vector<TclEvent> poll();
    bool ended() const;
    bool remote() const;
    void stop();

    struct Link;  // (tclsession.cpp: its process and pipes, and the thread reading it)

private:
    std::shared_ptr<Link> link_;
    u64 next_ = 0;
};

}  // namespace blit

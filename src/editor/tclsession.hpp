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
// A running command is interrupted with SIGINT, as Ctrl+C in a terminal
// does, where the program catches it (Vivado: the command ends in an error,
// the session stays). Tcl itself does not, and tclsh would end: so what
// runs the commands says its process id as it starts (\001P<pid>), for the
// asking (tcl_takes_interrupt) before a signal is sent.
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
    u64 pid() const { return pid_; }  // (the program's own id, once it has said it: tcl_hello)

private:
    void cut(std::vector<TclEvent>* out);  // (the answer under way ended short of its own end)
    u64 pid_ = 0;
    enum : u8 { kOutside, kOutput, kResult } at_ = kOutside;
    TclEvent cur_;
};

// The first thing sent: the program says its process id.
std::string tcl_hello();
// Sent after an interrupt: the command's end said once more, for a program
// that gives up the whole line it was reading, end mark and all.
std::string tcl_resync(u64 id);

// Whether a process outlives SIGINT: the sh command that asks for the
// signals it catches (Linux's /proc, else ps), and its answer read
// (kUnknown: it said nothing, the process being gone, or there is no way
// to ask).
enum class TclInterrupt : u8 { kTakes, kEnds, kUnknown };
std::string tcl_interrupt_probe(u64 pid);
TclInterrupt tcl_takes_interrupt(std::string_view said);

// A Tcl string's text as a word Tcl reads back as it was: in double quotes,
// with what would be substituted escaped.
std::string tcl_quote(std::string_view s);

// A condition in Vivado's Tcl: no design is open, or one with nothing in it
// (link_design's of a part alone), so that a checkpoint is to be opened.
constexpr std::string_view kVivadoNoDesign = "[catch {current_design} ::blit_d] || $::blit_d eq {} || (![catch {llength [get_cells -quiet]} ::blit_n] && $::blit_n == 0)";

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
    // The running command, `id`, interrupted (SIGINT to the program and what
    // it started). False: it is not up. Ask first whether it takes one.
    bool interrupt(u64 id);
    // The id of the process that runs the commands, on its machine (0: not said yet).
    u64 pid() const;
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

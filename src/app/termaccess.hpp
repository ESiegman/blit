#pragma once
// TermAccess: the terminals: one opened, a command run in one, bytes sent,
// its process, device and end, its links, and its text as the find box sees
// it; the terminals' split.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Doc;
struct KeptInfo;
struct LineWait;
struct TermLit;
class LinkTab;

class TermAccess {
public:
    virtual ~TermAccess() = default;

    // The board's streams open in tabs (its RTT channels, semihosting), each
    // with its tab's document.
    virtual std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> term_links() = 0;

    // The lines the monitors open have heard from their devices (serial, RTT,
    // semihosting), each with the wall-clock time (ns) it came at.
    virtual std::vector<std::pair<u64, std::string>> monitor_lines() = 0;

    // A terminal tab running `command` in `dir` (none: a shell), titled
    // `title`: its tab's number.
    virtual u64 term_open(const std::string& dir, const std::string& command, const std::string& title) = 0;

    // A terminal's program stopped (hard: killed).
    virtual void term_stop(u64 doc, bool hard) = 0;

    // A command run in a terminal tab of the build panel (as run_command), its
    // tab's number given back (a feature told when it ends by its own hook).
    virtual u64 term_run(const std::string& dir, const std::string& cmd, const std::string& title) = 0;

    // Bytes to a terminal tab's program, as typing goes (a serial tab's
    // device); what the terminals have to say taken in, their tabs drawn
    // again.
    virtual void term_send(const Doc& d, std::string_view bytes) = 0;
    // A file to a serial tab's device, what is typed meanwhile before the
    // rest of it; and the rest of it not sent: how many bytes that was.
    virtual void term_send_file(const Doc& d, std::string_view bytes) = 0;
    // A text file (called `name`) the same way, a line at a time (linepace.hpp); false: a file is being sent there already.
    virtual bool term_send_paced(const Doc& d, const std::string& name, std::string_view text, const LineWait& wait) = 0;
    virtual size_t term_file_stop(const Doc& d) = 0;
    virtual void term_sync() = 0;

    // A tab brought to the front of its split, the terminals' split shown
    // first if it is hidden (keys: its split given the keyboard too).
    virtual void tab_show_docked(u64 id, bool keys) = 0;

    // A terminal in the bottom panel.
    virtual void dock_terminal() = 0;

    // The terminal's text a key brings left out (it was sent as itself).
    virtual void term_drop_text() = 0;

    // A terminal in the terminals' split, the keyboard left where it was, and
    // its end told; a terminal's program's process and device.
    virtual u64 term_docked(const std::string& dir, const std::string& command, const std::string& title) = 0;
    // One left running by a blit that has gone, joined in a tab of the
    // terminals' split (keys: the keyboard on it); those open here whose
    // programs outlive blit: each its tab, and its number (termkeep.hpp).
    virtual u64 term_join(const KeptInfo& k, bool keys) = 0;
    virtual std::vector<std::pair<u64, std::string>> term_kept() = 0;
    virtual void term_ended(u64 doc, std::function<void(int)> then) = 0;
    virtual i64 term_pid(u64 doc) = 0;
    virtual std::string term_tty(u64 doc) = 0;
    virtual void term_let_go(u64 doc) = 0;  // (its program, which only held the terminal, is done)

    // What the terminals ask (appterm.hpp): the find box's key for a
    // terminal's text and what it finds on its rows (0, none: not open); the
    // terminal in front, else the one last used, brought to the front.
    virtual u64 find_term_key(u64 doc) = 0;
    virtual void find_term_lit(u64 doc, u64 first, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) = 0;
    virtual Doc* term_front_or_last() = 0;

    // A terminal's view brought to a line of its stored lines (~0: back to
    // live).
    virtual void term_view_line(const Doc& d, u64 line) = 0;
};

}  // namespace blit

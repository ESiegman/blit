// Terminals in the editor: a tab running a shell, here or on another
// machine through blit's agent, which moves among tabs and splits as a
// file's does. Ctrl+` shows them in a split along the bottom, the one the
// build's output uses, and hides it again (its programs keep running). Its
// program runs under a pseudo-terminal (pty.hpp); what it writes is read
// on a thread of its own and drawn by term.hpp's screen; keys and text go
// to it as a terminal sends them.
//
// The tabs, their splits (the terminals' split along the bottom among
// them) and the main loop are the app's (appterm.cpp); what is asked of it
// is TermTabs::Host (termtabs.hpp).
#include "termtabs.hpp"

#include <SDL3/SDL.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libproc.h>
#endif

#include <algorithm>
#include <cctype>
#include <deque>
#include <optional>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>

#include "amount.hpp"
#include "buildscan.hpp"
#include "config.hpp"
#include "crashscan.hpp"
#include "escapes.hpp"
#include "espidf.hpp"
#include "finder.hpp"
#include "findmore.hpp"
#include "fnv.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "json.hpp"
#include "keymap.hpp"
#include "keymods.hpp"
#include "linepace.hpp"
#include "linktab.hpp"
#include "look.hpp"
#include "luma.hpp"
#include "missing.hpp"
#include "mltbx.hpp"
#include "picture.h"
#include "process.hpp"
#include "projenv.hpp"
#include "pty.hpp"
#include "redact.hpp"
#include "pump.hpp"
#include "remote.hpp"
#include "threadstart.hpp"
#include "uri.hpp"
#include "windowshost.hpp"
#include "render.hpp"
#include "serialtab.hpp"
#include "shellint.hpp"
#include "term.hpp"
#include "termblocks.hpp"
#include "termkey.hpp"
#include "termkeep.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "wakepipe.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u32 kSelectionTone = 7;  // (Popup::tones: 1-6 the programs' backgrounds, 7 what is selected)
constexpr u32 kMatchTone = 6;      // (and while a search's matches are lit, 6 theirs: the programs have 1-5)

void wake() {
    post_wake(Wake::kTerm);
}

// A PNG a program sends a terminal (kitty's pictures), read by the system's reader.
bool read_picture(std::string_view bytes, std::vector<u8>* rgba, u32* w, u32* h) {
    BlitPicture p{};
    char err[128];
    if (!blit_picture_read(bytes.data(), bytes.size(), 8192, &p, err, sizeof err)) return false;
    rgba->assign(p.rgba, p.rgba + static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4);
    *w = static_cast<u32>(p.w), *h = static_cast<u32>(p.h);
    blit_picture_free(&p);
    return true;
}

// The full path of the one file of the list called `name` ("*.metal": the
// one with that extension); nothing when none is, or several are.
std::string file_named(const FileIndex& files, std::string_view name) {
    std::string found;
    const bool any = name.starts_with("*.");
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string_view p = files.path(i);
        if (any ? !p.ends_with(name.substr(1)) : p != name && !(p.ends_with(name) && p[p.size() - name.size() - 1] == '/')) continue;
        if (!found.empty()) return {};
        found = files.root + "/" + std::string(p);
    }
    return found;
}

// The 16 colours programs name, for a dark background and a light one.
const u32 kDark16[16] = {0x1E1E1E, 0xF14C4C, 0x23D18B, 0xF5F543, 0x3B8EEA, 0xD670D6, 0x29B8DB, 0xCCCCCC,
                         0x666666, 0xF14C4C, 0x23D18B, 0xF5F543, 0x3B8EEA, 0xD670D6, 0x29B8DB, 0xE5E5E5};
const u32 kLight16[16] = {0x000000, 0xCD3131, 0x00BC00, 0x949800, 0x0451A5, 0xBC05BC, 0x0598BC, 0x555555,
                          0x666666, 0xCD3131, 0x14CE14, 0xB5BA00, 0x0451A5, 0xBC05BC, 0x0598BC, 0xA5A5A5};

}  // namespace

// A terminal's tab: the program, its screen, and how it is drawn.
struct TermView {
    u64 doc = 0;    // its tab's
    mutable std::mutex mu;  // (the screen: written by the reader, drawn by the main thread)
    Term term{80, 24};
    // The program: here (a pseudo-terminal) or there (through the agent).
    // One kept (termkeep.hpp) is started, or joined, by the reader, which
    // sets pty (its process, no child of blit's; its terminal) before `in`:
    // pid() and tty() are what the main thread asks.
    Pty pty;
    std::unique_ptr<KeepSpec> keep_spec;  // (the reader's: one to start)
    std::string keep_id;                  // (one to join)
    std::string keep_with;                // (blit's own program, its keeper)
    std::shared_ptr<KeptLink> kept;       // (out_mu, until it is set; let go of only as the tab goes)
    std::atomic<bool> has_kept{false};    // (it is set)
    bool joins = false;                   // it was running before this blit (joined, not started)
    bool stays = false;                   // the tab goes, its program does not (blit quits)
    std::atomic<bool> joining{false};     // what it wrote before is being put on the screen: its size is that of then
    pid_t pid() const { return in >= 0 ? pty.pid : -1; }
    int tty() const { return in >= 0 ? pty.fd : -1; }
    // (mu: set by the reader, which alone reads them without it.)
    std::shared_ptr<Remote> conn;
    RemoteProc proc;
    // The connection as it is now, for the other threads, and its program's number there.
    std::shared_ptr<Remote> far(u32* id = nullptr) const {
        std::lock_guard lock(mu);
        if (id) *id = proc.id;
        return conn;
    }
    void far_signal(int sig) const {
        u32 id = 0;
        if (const std::shared_ptr<Remote> c = far(&id); c && id) c->kill(id, sig);
    }
    std::string host;  // empty: here
    std::atomic<int> in{-1};  // (set by the reader once a program on another machine has started)
    int out = -1;
    std::atomic<u64> running_ns{0};  // when its program started, in now_ns()'s time (0: not yet: a machine still connected to)
    WakePipe waker;                  // the reader's wait ended: something to write, or it is to stop (nudge)
    std::jthread reader;
    std::atomic<bool> told{false}, ended{false};
    bool unstarted = false;  // (there: it never started, and the screen says why; set before ended)
    bool keep = false;    // a command's (a build's): the tab stays when it ends, and says how it went
    std::atomic<bool> stopped{false}, stop_hard{false};  // (and it was ended from here: term_stop)
    std::atomic<bool> let_go{false};  // (or no longer needed: TermTabs::let_go)
    std::string command;  // (that command)
    std::string title;    // the tab's name, whatever the program calls itself
    std::string dir;      // the folder it was started in
    // A follow-file tab's: `tail -F` on the file, started by sh, which says
    // first (in an OSC of its own) the byte tail starts at; its output is
    // the file's bytes as they are (the terminal's \n not made \r\n there:
    // here), so that where it has got to is known, and tail is started
    // again from there when the connection to the machine it runs on came
    // back without it.
    bool follow = false;
    std::string follow_path;  // (its path there)
    std::atomic<u64> follow_from{0}, follow_read{0};  // (the reader's) the byte tail started at, from 1 (0: not said yet); bytes of the file read since
    std::string follow_said;  // (the reader's: what came before tail's start was said)
    bool follow_skip = false;  // (the reader's: the first line, which tail started part way into, left off)
    bool follow_cr = false;    // (the reader's: the last byte fed was a \r)
    bool started_again = false;  // (the reader's: tail started again there, the reader to go on reading it)
    // The marks of its shell's commands, drawn: each prompt in the view down
    // the left margin, each command's end in the whole of what is kept down
    // the right edge (when there is more than the view); and the command
    // gone to last.
    TextBox prompts_box, ends_box;
    u64 marks_drawn = ~0ull;
    i64 chosen = -1;     // (its index in the terminal's commands, while it is the same one)
    u64 chosen_line = 0;  // (its prompt's line, which says it is)
    // A serial monitor's (serialtab.hpp): the program is the device on a
    // port, whose descriptor `in` and `out` are while it is open. On another
    // machine (pump: its id's host) they are the pipes of blit's agent there,
    // run as the port's pump (pump.hpp), and far_err its news.
    std::shared_ptr<SerialTab> serial;
    bool pump = false;
    int far_err = -1;
    // A board's stream's (linktab.hpp): an RTT channel, its semihosting
    // output; read by its link's thread, which typing goes down.
    std::shared_ptr<LinkTab> link;
    StreamTab* stream() const { return serial ? static_cast<StreamTab*>(serial.get()) : link.get(); }
    // A build's: its output read for problems, on the reader's thread, and
    // what that found, for the main thread to take (term_sync).
    std::unique_ptr<BuildScan> scan;
    // And its crash dumps, decoded (their lines put on the screen under the
    // dump, the crashes handed over with the problems).
    std::unique_ptr<CrashScan> crash;
    std::vector<CrashScan::Insert> crash_lines;  // (the reader's own)
    std::vector<std::string> cores;              // core dumps found in it (scan_mu)
    std::vector<FlashDumpSaid> flash_dumps;      // what it said of a dump kept in its flash (scan_mu)
    std::mutex scan_mu;
    std::vector<BuildProblem> scanned;   // (scan_mu)
    std::vector<std::string> scan_dirs;  // (scan_mu) the folders the build said it went into
    u64 scan_dirs_gen = 0;
    std::vector<BuildScan::TestResult> scan_results;  // (scan_mu) the tests' results it gave, and what it came to
    BuildScan::Outcome scan_outcome;                   // (scan_mu)
    u64 scan_outcome_gen = 0;
    bool scan_outcome_new = false;  // (scan_mu)
    BuildScan::Progress scan_progress;  // (scan_mu) how far an engine it runs has got (buildprogress.cpp)
    u64 scan_progress_gen = 0;
    bool scan_progress_new = false;     // (scan_mu)
    // How far the build has got by its own count (Ninja's [n/m], CMake's
    // [ 42%]: ninjaprogress.hpp), read on the reader's thread; the line not
    // ended yet kept for the next piece (the reader's own).
    BuildSteps scan_steps;          // (scan_mu)
    bool scan_steps_new = false;    // (scan_mu)
    std::string steps_tail;
    std::atomic<bool> scan_news{false};
    // (On another machine) the addresses its programs printed that a
    // browser here could reach once forwarded (a notebook's token URL, "listening
    // on port 8000"): its lines read on the reader's thread with their escape
    // sequences left out, what they named handed over under scan_mu.
    std::string printed_line;  // (the reader's: the line so far)
    EscapeScan printed_esc;    // (the reader's)
    std::vector<PrintedPort> printed;  // (scan_mu)
    // Predictive echo (terminal.predict; a terminal on another machine,
    // after Mosh): each character typed and where it will show, drawn
    // there underlined until the screen has it; one the screen has
    // otherwise, or no echo in time (a password), and none are guessed
    // until Return. (mu)
    struct Guess {
        u32 row, col, cp;
        u64 at;
    };
    std::vector<Guess> guesses;
    bool guess_off = false;
    u64 echo_ns = 0;    // the last echo's time (0: none seen yet)
    u64 guess_gen = 0;  // (drawn again when it changes)
    bool guess_shown = false;  // (the last frame drew them)
    // (mu held) After output: the guesses the screen now has go (their
    // echo's time kept); one the cursor has passed that it has otherwise
    // stops the guessing.
    void guess_check() {
        if (guesses.empty()) return;
        if (term.alt_screen()) return guess_stop(false);
        const u64 now = now_ns();
        while (!guesses.empty()) {
            const Guess& g = guesses.front();
            if (g.row >= term.rows() || g.col >= term.cols()) return guess_stop(true);
            const u32 r = term.cursor_row();
            const u32 there = term.at(g.row, g.col).cp & kTermCpMask;
            const bool passed = r > g.row || (r == g.row && (term.cursor_col() > g.col || (term.cursor_col() == g.col && there == g.cp && g.col + 1 == term.cols())));
            if (!passed) return;
            if (there != g.cp) return guess_stop(true);
            echo_ns = now - g.at;
            guesses.erase(guesses.begin());
            ++guess_gen;
        }
    }
    void guess_stop(bool off) {
        guesses.clear();
        guess_off |= off;
        ++guess_gen;
    }
    std::atomic<bool> printed_news{false};
    // (The reader's: a sanitizer's report has begun in a shell's output, one
    // with no build's scan of its own, since the main thread last looked.)
    std::atomic<bool> sanitizer_news{false};
    std::string sanitizer_tail;  // (the reader's: the end of the bytes before, for a header cut between two reads)
    void printed_feed(std::string_view got) {
        for (const char c : got) {
            if (printed_esc.take(c) != EscapeScan::kText) continue;
            if (c == '\n' || c == '\r') {
                if (printed_line.empty()) continue;
                std::vector<PrintedPort> found = ports_printed(printed_line);
                printed_line.clear();
                if (found.empty()) continue;
                std::lock_guard lock(scan_mu);
                for (PrintedPort& f : found) printed.push_back(std::move(f));
                printed_news = true;
            } else if (printed_line.size() < 4096) {
                printed_line += c;
            }
        }
    }
    // (scan_mu) The folder's files, listed on the reader's thread the first
    // time a bare name is in none of the folders tried: the scan's, and
    // Cmd+click's once there.
    std::shared_ptr<const FileIndex> scan_files;
    u64 started_ns = 0;
    std::atomic<int> status{0};
    std::optional<std::string> end_missing;  // what it lacked, once it has ended (missing_of)
    // The Python console's: what was sent to it before it could take a
    // paste (it has not started yet), for when it can.
    bool python = false;
    std::string waiting;
    bool takes_pastes = false;  // (it has asked for them once: Python's own prompt, IPython)
    // Drawn as.
    TextBox box;
    u64 drawn = ~0ull;
    u32 cols = 0, rows = 0;
    int x = 0, y = 0, area_w = 0, area_h = 0, pad_x = 0, pad_y = 0;  // (area: the tab, as last laid out)
    int cw = 0, ch = 0;  // (and its cells: a zoomed split's are its own size, though its cells are the window's font's)
    float palette[32][4] = {};
    float tones[8][4] = {};
    u64 scroll = 0;  // rows scrolled into view above the last ones (0: the screen), of those shown
    // Outputs folded or filtered (termblocks.hpp): the rows left out of the
    // view, and what is said at the right of each command's prompt in it
    // (where a click folds it, or opens it), as last drawn. The rows of the
    // view (from 0) and what is kept (an index, from the oldest) are turned
    // into each other here and nowhere else. (mu held)
    TermBlocks blocks;
    struct Tag {
        u32 row, col0, col1;
        u64 id;
    };
    std::vector<Tag> tags;
    // What was heard of it: its bells, and its last command that ended (mu held;
    // joined to one kept: not what came before); whether its bell has been said.
    u64 bells_heard = 0, ends_heard = 0, marks_heard = 0;
    bool bell_said = false;
    void news_taken() {
        bells_heard = term.bells();
        marks_heard = term.commands_generation();
        for (const TermCommand& c : term.commands())
            if (c.ended) ends_heard = c.id;
    }
    u64 folds_seen = 0;  // (the last command looked at for terminal.fold_over)
    u64 deep() {  // how far back the view goes
        blocks.update(term);
        const u64 n = blocks.count(), screen = term.rows();
        return n > screen ? n - screen : 0;
    }
    u64 top_place() {
        const u64 d = deep();
        return d - std::min(scroll, d);
    }
    u64 row_index(u32 row) {  // (~0: below the last row there is)
        const u64 place = top_place() + row;
        return place < blocks.count() ? blocks.index(place) : ~0ull;
    }
    i64 index_row(u64 index) {  // (less than 0, or past the rows: out of view; a row left out: kNoRow)
        const u64 top = top_place();
        return blocks.hidden(index) ? kNoRow : static_cast<i64>(blocks.places(index)) - static_cast<i64>(top);
    }
    static constexpr i64 kNoRow = INT64_MIN;
    void top_at(u64 index) {  // the view's top there (as far as it goes)
        const u64 d = deep();
        scroll = d - std::min(blocks.places(index), d);
    }
    void show_index(u64 index) {  // a row about to be gone to: no fold hides it
        blocks.update(term);
        if (const u64 id = blocks.hider(index)) blocks.open(id), blocks.update(term);
    }
    // What is scrolled back to and what is selected stay on their own lines
    // while the program goes on writing: both are kept as of the last look
    // (held), and hold() brings them to what the terminal has now, before
    // either is read or changed; placed() is for whoever scrolled. (mu held,
    // the main thread's)
    struct Held {
        u64 gone = 0, wraps = 0;   // the lines gone off the history's top, and how often all was wrapped again
        bool alt = false;
        u64 scroll = 0, top = 0;   // the view, and its top line, counted from the first there ever was
    } held;
    u64 first_line() const { return term.alt_screen() ? 0 : term.lines_gone(); }
    void hold() {
        const u64 gone = first_line();
        const bool same = held.alt == term.alt_screen() && held.wraps == term.rewraps();
        if (!same) {
            selected = selecting = false;  // (other lines, or wrapped again: the places chosen are not where they were)
        } else if (const u64 by = gone - held.gone; by && (selected || selecting)) {
            if (selected && sel_line1 < by) selected = false;
            auto up = [by](u64& line, u32& col) {
                if (line < by) line = 0, col = 0;
                else line -= by;
            };
            up(sel_line0, sel_col0), up(sel_line1, sel_col1), up(anchor_line, anchor_col);
        }
        if (same && scroll && scroll == held.scroll) top_at(held.top > gone ? held.top - gone : 0);
        placed();
    }
    void placed() {
        held = {first_line(), term.rewraps(), term.alt_screen(), scroll, 0};
        if (scroll) held.top = held.gone + blocks.index(top_place());
    }
    // What is selected, from (line, column) to (line, column), lines counted
    // from the oldest in the history.
    bool selecting = false, selected = false;
    u64 sel_line0 = 0, sel_line1 = 0, anchor_line = 0;
    u32 sel_col0 = 0, sel_col1 = 0, anchor_col = 0;
    // Copy mode: Vim's Normal mode over the lines the terminal keeps (its
    // history and its screen), while the program goes on writing below.
    // Lines are counted as a picture's are, from the first the terminal
    // ever had, so that the cursor stays on its line as lines scroll by.
    struct Vi {
        bool on = false;
        u64 line = 0, top = 0;  // the cursor's line, and the view's top line
        u32 col = 0, want = 0;  // its column, and the column j and k keep to
        int visual = 0;         // 0 none, 1 characters (v), 2 lines (V)
        u64 vline = 0;
        u32 vcol = 0;           // (where the visual selection started)
        std::string pending;    // a key waiting for the next (g, y), and a count
        bool prompt = false;    // / or ? being typed
        bool back = false;      // (the search goes up: ?)
        std::string typed, pattern, said;
        bool pattern_back = false;
        u64 gen = 0;            // (counts its changes: the tab is drawn again)
    } vi;
    std::optional<TermKey> ctrl_backslash;  // Ctrl+\ was typed: Ctrl+N next is copy mode, anything else sends it on
    // Typing broadcast to every terminal that has this on.
    bool broadcast = false;
    // Keys as its program asked for them (keyreport.hpp): the key whose text
    // is still to come; those pressed that are told as they are let go of;
    // the number each is told with; and, here, the program in front as the
    // reader heard keys asked for (its process group), and how often.
    std::optional<TermKey> key_typed;
    std::vector<u32> keys_held;
    u32 key_serial = 0;
    pid_t keys_owner = 0;  // (mu)
    u64 keys_asked = 0;    // (the reader's)
    // Alt held with a key that types, on Linux: its text, when it comes, sent after ESC (Meta).
    bool alt_text = false;
    // The keyboard told the program it has (focus events, 1004), and synchronized
    // output: whether the screen was last drawn while one was under way.
    bool focus_told = false;
    u64 colours_told = 0;
    u64 size_wanted = 0, size_since = 0;  // (the size its split last asked for, columns << 32 | rows, and since when: a new width waits until it settles)  // (the theme's colours last given the Term, for programs that ask: a hash of them)
    // The mouse, told to a program that asked for it: the button held (-1:
    // none), the cell it was last told of, and the wheel's part notches.
    int mouse_button = -1;
    u32 mouse_row = ~0u, mouse_col = ~0u;
    float wheel_left = 0;
    float rows_left = 0;  // (and of the view's rows, scrolled through the history)
    // Its pictures on the GPU, one for each picture's pixels (kitty's image
    // put there twice is one), as of the screen's count of pictures.
    Renderer* gpu = nullptr;
    std::vector<std::pair<std::shared_ptr<const std::vector<u8>>, u32>> pics;
    u64 pics_gen = ~0ull;
    u32 pics_device = 0;  // (the renderer's device generation they are on)

    ~TermView() {
        link.reset();  // (its link's thread stopped: it draws on the screen here)
        // The program is hung up on (a shell ends), and the reader stops.
        far_signal(SIGHUP);
        if (has_kept && !stays) kept->end(false);
        else if (!ended && !has_kept) signal_group(pid(), SIGHUP);
        reader.request_stop();
        if (reader.joinable()) reader.join();
        far_signal(SIGHUP);  // (started meanwhile)
        if (has_kept && !stays) kept->end(false);
        if (in >= 0 && in != out) ::close(in);
        if (far_err >= 0) ::close(far_err);
        if (out >= 0 && serial && !pump) serial_close(out);  // (its hold on the port let go of: serial.hpp)
        else if (out >= 0) ::close(out);
        if (pty.pid > 0 && !ended && !has_kept) {  // (not one the reader has seen end and reaped, nor one kept, its keeper's)
            // (A moment to end by itself: a shell writes its history when it is hung up on.)
            if (process_wait(pty.pid, 200) == kProcessRunning) {
                // A shell that ignores the hangup does not get to keep the tab, or its programs, alive.
                signal_group(pty.pid, SIGKILL);
                process_wait(pty.pid);
            }
        }
        if (conn && proc.id && !ended) {
            // The program there is reaped, on a thread of its own: the connection keeps a record
            // and descriptors for it until it is, and it may be slow to end.
            thread_start([c = conn, id = proc.id] {
                c->end(id, 0, 2000);
            }).detach();
        }
        if (gpu)
            for (const auto& [pixels, id] : pics) gpu->image_drop(id);
    }

    // On another machine: its connection (made now if it is not there yet)
    // and the program started there, before anything can be read.
    std::string remote_dir, remote_err;
    std::vector<std::string> remote_argv, remote_env;
    bool remote_login = false;  // (the user's own shell: PowerShell on a Windows machine)
    bool start_remote(std::stop_token& stop) {
        auto say = [&](const std::string& what) {
            std::lock_guard lock(mu);
            term.feed(what);
        };
        {
            std::lock_guard lock(mu);
            term.set_own_host({});  // (whatever name the shell there gives its machine)
        }
        say("\x1b[2mConnecting to " + hop_label(host) + "\xE2\x80\xA6\x1b[0m\r");
        if (!told.exchange(true)) wake();
        std::string there;
        std::shared_ptr<Remote> c;
        for (int waited = 0; !c && waited < kRemoteWaitMs && !stop.stop_requested() && !stopped; waited += 250) {
            c = remote_for(remote_dir, &there, 250);
            if (!c) {
                std::string h;
                split_remote(remote_dir, &h, &there);
                bool failed = false;
                for (const std::shared_ptr<Remote>& r : Remote::all()) failed |= r->host() == h && r->state() == Remote::kFailed;
                if (failed) break;
            }
        }
        if (stopped) {  // (TermTabs::stop, meanwhile: nothing to end there yet, and nothing is started)
            say("\x1b[K\x1b[33m[stopped before it started]\x1b[0m\r\n");
            return false;
        }
        if (!c) {
            say("\x1b[K\x1b[31m" + remote_error(remote_dir) + "\x1b[0m\r\n");
            return false;
        }
        u32 h, w;
        {
            std::lock_guard lock(mu);
            h = term.rows(), w = term.cols();
        }
        std::string err;
        RemoteProc p;
        p.keep = true;  // (it outlives a dropped connection, and is taken back with what it wrote meanwhile)
        p.work = keep && !follow;  // (a task's counts as working while it runs: a shell's only while a program is in front of it)
        // (A Windows machine's shell is PowerShell, the newer where it is
        // there. A file is followed with no terminal: Windows's writes what
        // it is given again in its own way, and the file's bytes are wanted.)
        if (c->windows() && remote_login) remote_argv = {c->which("pwsh").empty() ? "powershell" : "pwsh", "-NoLogo"};
        if (c->windows() && follow) h = w = 0, p.errors = false;
        p.shell = !keep;  // (a shell's is given the askpass only with remote.askpass_terminals; a command's always)
        if (!c->spawn(remote_argv, there, remote_env, &p, &err, h, w)) {
            say("\x1b[K\x1b[31mCannot start a shell on " + host + ": " + err + "\x1b[0m\r\n");
            return false;
        }
        if (p.err >= 0) ::close(p.err);  // (a terminal's errors come with its output)
        ::fcntl(p.in, F_SETFL, ::fcntl(p.in, F_GETFL) | O_NONBLOCK);
        {
            std::lock_guard lock(mu);
            conn = c;
            proc = p;
        }
        out = p.out;
        running_ns = now_ns();
        in = p.in;
        if (stopped) conn->kill(proc.id, stop_hard ? SIGKILL : SIGINT);  // (asked as it was being started: stop() had no program yet)
        say("\x1b[K");
        {
            // The size again, in pixels too (kitten's icat, timg and yazi
            // ask; kSpawnPty carries none), and as it is now: it may have
            // changed while connecting.
            std::lock_guard lock(mu);
            conn->resize(proc.id, term.rows(), term.cols(), term.cols() * term.cell_w(), term.rows() * term.cell_h());
        }
        return true;
    }

    // A program here that outlives blit: its keeper started, or the one
    // there is joined, and what it wrote before put on the screen. Where
    // none can be had, the program is started as any other: it ends with
    // blit, and all else is as it was.
    bool start_kept(std::stop_token& stop) {
        std::string why;
        if (keep_spec) {
            keep_id = kept_start(keep_with, *keep_spec, &why);
            if (keep_id.empty()) {
                if (!pty_spawn(keep_spec->argv, keep_spec->cwd, keep_spec->env, keep_spec->rows, keep_spec->cols, &pty, &why)) {
                    std::lock_guard lock(mu);
                    term.feed("\x1b[31mCannot start a terminal: " + why + "\x1b[0m\r\n");
                    return false;
                }
                out = pty.fd;
                begun(pty.fd);
                return true;
            }
        }
        std::shared_ptr<KeptLink> l = KeptLink::join(keep_id, &why);
        if (!l) {
            std::lock_guard lock(mu);
            term.feed("\x1b[31mCannot join the terminal kept: " + why + "\x1b[0m\r\n");
            return false;
        }
        pty.pid = static_cast<pid_t>(l->info().pid);
        pty.fd = l->tty();
        out = l->out();
        started_ns = now_ns() - l->info().ran_ms * 1'000'000;
        kept = l;
        has_kept = true;
        for (KeptPiece p; !stop.stop_requested() && l->past(&p);) {
            if (joins) {
                std::lock_guard lock(mu);
                term.set_clock(p.at_ns);
                if (p.cols) term.resize(p.cols, p.rows);
            }
            for (std::string_view rest = p.bytes; !rest.empty() && !stop.stop_requested();) {  // (a part at a time: the screen is drawn meanwhile)
                const std::string_view part = rest.substr(0, 65536);
                rest.remove_prefix(part.size());
                take(part, !joins);
            }
        }
        if (joins) {
            std::lock_guard lock(mu);
            term.set_clock(0);
            std::string gone;
            (void)term.take_clipboard(&gone);  // (what it asked for then is not done again)
            (void)term.take_notes();
            news_taken();
        }
        joining = false;
        begun(pty.fd);
        {
            std::lock_guard lock(mu);
            size_told();  // (as it is now: it may have changed meanwhile)
        }
        if (!told.exchange(true)) wake();
        return true;
    }
    // Its program runs: what was typed meanwhile goes to it, and the stop asked for.
    void begun(int fd) {
        std::string typed;
        {
            std::lock_guard lock(out_mu);
            running_ns = now_ns();
            in = fd;
            starting = false;
            typed.swap(early);
        }
        if (!typed.empty()) put(typed);
        if (stopped) signal_group(pty.pid, stop_hard ? SIGKILL : SIGINT);
        if (let_go) ::kill(pty.pid, SIGTERM);
    }
    // Its size told to the program, in pixels too. (mu held)
    void size_told() {
        const u32 w = term.cols() * term.cell_w(), h = term.rows() * term.cell_h();
        if (has_kept) kept->resize(term.cols(), term.rows(), w, h);
        else if (tty() >= 0) pty_resize(tty(), term.rows(), term.cols(), w, h);
    }

    // What the scan has found, handed over (on the reader's thread).
    u64 scan_fed = 0;  // (a follow-file tab's: when its scan was last fed what it has not handed over yet)
    void scan_hand_over() {
        const bool crashed = crash && (!crash->found().empty() || !crash->cores().empty() || !crash->flash_dumps().empty());
        if (scan->found().empty() && scan->dirs_gen() == scan_dirs_gen && scan->test_results().empty() && scan->outcome_gen() == scan_outcome_gen &&
            scan->progress_gen() == scan_progress_gen && !crashed)
            return;
        {
            std::lock_guard lock(scan_mu);
            for (BuildProblem& p : scan->found()) scanned.push_back(std::move(p));
            if (crashed) {
                for (BuildProblem& p : crash->found()) scanned.push_back(std::move(p));
                crash->found().clear();
                for (std::string& c : crash->cores()) cores.push_back(std::move(c));
                crash->cores().clear();
                flash_dumps.insert(flash_dumps.end(), crash->flash_dumps().begin(), crash->flash_dumps().end());
                crash->flash_dumps().clear();
            }
            if (scan->dirs_gen() != scan_dirs_gen) scan_dirs = scan->dirs();
            for (BuildScan::TestResult& r : scan->test_results()) scan_results.push_back(std::move(r));
            if (scan->outcome_gen() != scan_outcome_gen) scan_outcome = scan->outcome(), scan_outcome_new = true;
            if (scan->progress_gen() != scan_progress_gen) scan_progress = scan->progress(), scan_progress_new = true;
        }
        scan->found().clear();
        scan->test_results().clear();
        scan_dirs_gen = scan->dirs_gen();
        scan_outcome_gen = scan->outcome_gen();
        scan_progress_gen = scan->progress_gen();
        scan_news = true;
    }

    // A serial port's: opened by the tab (and opened again after a hang-up
    // or a release for flashing, which it waits for), read here; what it
    // sends kept and drawn by the tab, and what was asked of its lines done
    // here, between reads. Nothing ends it but the tab closing.
    void serial_loop(std::stop_token stop) {
        SerialTab& s = *serial;
        char buf[65536];
        while (!stop.stop_requested()) {
            if (out < 0) {
                const int fd = s.open_wait(stop);
                if (fd < 0) return;
                std::lock_guard lock(out_mu);
                unsent_drop();
                out = fd;
                in = fd;
                continue;
            }
            const bool backed_up = backed.load();
            pollfd p[2] = {{out, static_cast<short>(POLLIN | (backed_up ? POLLOUT : 0)), 0}, {s.wake_fd(), POLLIN, 0}};
            const int r = ::poll(p, 2, WakePipe::most(s.wake_fd(), sooner(s.wait_ms(), pace_ms())));
            if (r < 0 && errno != EINTR) {
                port_gone(std::strerror(errno));
                continue;
            }
            if (r > 0 && (p[1].revents & POLLIN)) s.drain();
            s.run_ops(out);
            if (s.release_wanted()) {
                port_gone(SerialTab::kReleasedWhy);
                continue;
            }
            pace_on();
            if (r <= 0) continue;
            if (backed_up && (p[0].revents & (POLLOUT | POLLERR))) flush_backlog();
            if (p[0].revents & POLLIN) {
                const ssize_t k = ::read(out, buf, sizeof buf);
                if (k > 0) {
                    // (The tab's recogniser of lines, the crash decoder's
                    // place, is fed here too, on this thread: SerialTab::set_scan.)
                    const std::string reply = s.take(buf, static_cast<size_t>(k), SerialTab::wall_ns());
                    if (!reply.empty()) send(reply);  // (the Term's answers: where the cursor is, what terminal this is)
                    pace_heard({buf, static_cast<size_t>(k)});
                    if (!told.exchange(true)) wake();
                    continue;
                }
                if (k < 0 && (errno == EAGAIN || errno == EINTR)) continue;
                port_gone(k == 0 || errno == EIO || errno == ENXIO || errno == ENODEV ? "hung up" : std::strerror(errno));
            } else if (p[0].revents & (POLLHUP | POLLERR | POLLNVAL)) {
                port_gone("hung up");
            }
        }
    }

    // The port closed (it hung up, or is let go of): nothing more is written
    // to it, and the tab waits for it to come back.
    void port_gone(const char* why) {
        {
            std::lock_guard lock(out_mu);
            in = -1;
            serial_close(out);
            out = -1;
            unsent_drop();
        }
        serial->lost(why, SerialTab::wall_ns());
        if (!told.exchange(true)) wake();
    }

    // A serial port on another machine: blit's agent there, run as the
    // port's pump (blit-agent --serial, pump.hpp), opens it, waits for it
    // when it hangs up, lets go of it for a flash and does what is asked of
    // its lines and speed, each at its time, there; its output is what the
    // device sends, and what it says of the port (its errors, a line each)
    // is told to the tab, which is then as one here is. What is typed goes
    // to its input with each 0xFF doubled (send), and what is asked of the
    // port between, escaped. When the connection goes, so does the pump
    // (it is not kept: the port is let go of there), and the tab waits for
    // the connection to come back, then starts another.
    void serial_far_loop(std::stop_token stop) {
        SerialTab& s = *serial;
        const std::string far = s.id().host;
        const std::string root = remote_prefix(far) + "/";
        char buf[65536];
        // Waited for a while, or until the tab is asked something.
        auto pause = [&](int ms) {
            pollfd w{s.wake_fd(), POLLIN, 0};
            const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000ull;
            for (u64 now = now_ns(); !stop.stop_requested() && now < until; now = now_ns())
                if (::poll(&w, 1, WakePipe::most(w.fd, static_cast<int>((until - now) / 1'000'000ull) + 1)) > 0) s.drain();
        };
        u64 asked = 0;  // (when the connection was last asked for)
        while (!stop.stop_requested()) {
            // The connection: made when there is none. One that went is made
            // again by Remote itself, on its own schedule, while this tab
            // wants it (remote_sync); one that could not be made at all is
            // asked for again now and then.
            std::shared_ptr<Remote> c;
            for (const std::shared_ptr<Remote>& r : Remote::all())
                if (r->host() == far) c = r;
            if (!c || (c->state() == Remote::kFailed && !c->retrying() && !c->stopped() && now_ns() - asked >= 10'000'000'000ull)) {
                c = Remote::get(far);
                asked = now_ns();
            }
            if (c->state() != Remote::kReady && !c->wait_ready(250)) {
                s.waiting(remote_error(root));
                pause(250);
                continue;
            }
            if (c->agent_level() < 6) {  // (blit brings its own agent, so one older is met only when the agents kept were built from older sources)
                s.waiting("blit's agent on " + far + " is too old to open a serial port there");
                pause(5000);
                continue;
            }
            const SerialPortId id = s.id();
            std::vector<std::string> argv = {c->agent_path(), "--serial", id.path, serial_text(s.config())};
            if (!id.serial.empty()) {  // (the device it is on, known: found again there by it, wherever it is now)
                char ids[16];
                std::snprintf(ids, sizeof ids, "%04x:%04x", id.vid, id.pid);
                argv.insert(argv.end(), {id.serial, ids, std::to_string(id.iface)});
            }
            RemoteProc p;
            std::string err;
            if (!c->spawn(argv, {}, {}, &p, &err)) {
                s.waiting("cannot start blit's agent on " + far + " (" + err + "), trying again");
                pause(1000);
                continue;
            }
            ::fcntl(p.in, F_SETFL, ::fcntl(p.in, F_GETFL) | O_NONBLOCK);
            {
                std::lock_guard lock(mu);
                conn = c;
                proc = p;
            }
            {
                std::lock_guard lock(out_mu);
                unsent_drop();
                out = p.out;
                in = p.in;
                far_err = p.err;
            }
            bool released = false;  // (as the pump was last asked)
            bool shown_released = false;  // (as the tab was last told)
            std::string said;  // (its news, up to the end of a line)
            auto news = [&](const std::string& line) {
                PumpNews n;
                if (!pump_news_parse(line, &n)) return;
                switch (n.kind) {
                    case PumpNews::kId: s.far_id(n.id); break;
                    case PumpNews::kOpen: shown_released = false, s.far_open(n.text); break;
                    case PumpNews::kWait: s.far_wait(n.text); break;
                    case PumpNews::kGone: s.lost(n.text, SerialTab::wall_ns()); break;
                    case PumpNews::kReleased:
                        if (!shown_released) s.lost(SerialTab::kReleasedWhy, SerialTab::wall_ns());
                        shown_released = true;
                        break;
                    case PumpNews::kDone: s.far_done(n.n, true, {}); break;
                    case PumpNews::kFail: s.far_done(n.n, false, n.text); break;
                    case PumpNews::kError: s.tell(n.text, 1); break;
                }
            };
            auto read_news = [&]() {
                const ssize_t k = ::read(far_err, buf, sizeof buf);
                if (k <= 0) return k < 0 && (errno == EAGAIN || errno == EINTR);  // (false: it has ended)
                said.append(buf, static_cast<size_t>(k));
                for (size_t nl; (nl = said.find('\n')) != std::string::npos; said.erase(0, nl + 1)) news(said.substr(0, nl));
                return true;
            };
            bool err_open = true;
            while (!stop.stop_requested()) {
                // What was asked of the port, and whether it is to be let go of, to the pump.
                if (std::string ops = s.far_ops(); !ops.empty()) put(ops);
                if (s.release_wanted() != released) {
                    released = !released;
                    put(released ? pump_release() : pump_reclaim());
                }
                const bool backed_up = backed.load();
                pollfd f[4] = {{out, POLLIN, 0}, {err_open ? far_err : -1, POLLIN, 0}, {s.wake_fd(), POLLIN, 0}, {backed_up ? in.load() : -1, POLLOUT, 0}};
                const int r = ::poll(f, 4, WakePipe::most(s.wake_fd(), pace_ms()));
                if (r < 0 && errno != EINTR) break;
                pace_on();
                if (r <= 0) continue;
                if (f[2].revents & POLLIN) s.drain();
                if (backed_up && (f[3].revents & (POLLOUT | POLLERR | POLLHUP))) flush_backlog();
                if (f[1].revents & (POLLIN | POLLHUP | POLLERR)) err_open = read_news();
                if (f[0].revents & (POLLIN | POLLHUP | POLLERR)) {
                    const ssize_t k = ::read(out, buf, sizeof buf);
                    if (k > 0) {
                        const std::string reply = s.take(buf, static_cast<size_t>(k), SerialTab::wall_ns());
                        if (!reply.empty()) send(reply);  // (the Term's answers)
                        pace_heard({buf, static_cast<size_t>(k)});
                        if (!told.exchange(true)) wake();
                    } else if (k == 0 || (errno != EAGAIN && errno != EINTR)) {
                        break;  // (the pump has ended)
                    }
                }
            }
            // The pump has ended (or the tab is closing): what it said last, then its end.
            for (int i = 0; err_open && i < 50 && !stop.stop_requested(); ++i) {
                pollfd f{far_err, POLLIN, 0};
                if (::poll(&f, 1, 20) <= 0) break;
                err_open = read_news();
            }
            if (stop.stop_requested()) return;  // (the destructor ends and reaps it)
            {
                std::lock_guard lock(out_mu);
                in = -1;
                ::close(p.in);
                out = -1;
                unsent_drop();
            }
            ::close(p.out);
            ::close(far_err);
            far_err = -1;
            const int st = c->end(p.id, 0, 3000);
            {
                std::lock_guard lock(mu);
                proc = {};
            }
            s.far_lost();
            const bool up = c->state() == Remote::kReady;
            const std::string why = up ? "blit's agent on " + far + " stopped reading it" : "connection to " + far + " lost";
            if (s.is_open()) s.lost(why, SerialTab::wall_ns());
            if (st == 2) {  // (it said what it was given cannot be used: trying again will not make it better)
                s.waiting("not opened");
                while (!stop.stop_requested()) pause(1000);
                return;
            }
            pause(up ? 1000 : 250);
        }
    }

    // What the program wrote (now; or before, for one joined: its questions
    // have been answered, what it asked for done), onto the screen, and read
    // for what a build says.
    void take(std::string_view bytes, bool now) {
        heard += bytes.size();
        std::string_view got = bytes;
        std::string followed;
        if (follow) {
            followed = follow_take(got);
            got = followed;
            if (got.empty()) return;
        }
        // (A crash dump's decoded lines go on the screen under the
        // line each decodes, between the bytes before and after it.)
        crash_lines.clear();
        if (crash) crash->feed(got, &crash_lines);
        std::string reply;
        std::vector<std::string> shown;  // (the rows to the cursor, for an engine that draws its bars in place: BuildScan::screen)
        const bool in_place = scan && scan->wants_screen();
        {
            std::lock_guard lock(mu);
            size_t at = 0;
            for (const CrashScan::Insert& c : crash_lines) {
                term.feed(got.substr(at, c.at - at));
                term.feed(c.text);
                at = c.at;
            }
            term.feed(got.substr(at));
            if (tty() >= 0 && term.keys_asked() != keys_asked) {
                keys_asked = term.keys_asked();
                keys_owner = now ? ::tcgetpgrp(tty()) : 0;  // (one from before was asked for by who knows which)
            }
            guess_check();
            reply = term.take_reply();
            if (in_place)
                for (u32 row = 0; row <= term.cursor_row() && row < term.rows(); ++row) shown.push_back(term.row_text(row));
        }
        if (now && !reply.empty()) send(reply);
        if (!host.empty() && !follow) printed_feed(got);
        if (now && !scan && !follow) {  // (a shell's: a sanitizer's report begun, offered as problems: appterm.cpp)
            const std::string look = sanitizer_tail + std::string(got);
            for (const std::string_view h : {"ERROR: AddressSanitizer", "ERROR: LeakSanitizer", "WARNING: ThreadSanitizer", "WARNING: MemorySanitizer",
                                             "ERROR: HWAddressSanitizer", ": runtime error: "})
                if (look.find(h) != std::string::npos) {
                    sanitizer_news = true;
                    break;
                }
            sanitizer_tail = look.substr(look.size() > 32 ? look.size() - 32 : 0);
        }
        if (scan) {  // (before the main thread is told: it takes what was found when it is)
            if (!follow) {  // (the build's own count of its steps, the last said)
                steps_tail += got;
                if (BuildSteps st; build_steps_scan(steps_tail, &st)) {
                    std::lock_guard lock(scan_mu);
                    if (!(st == scan_steps)) scan_steps = st, scan_steps_new = true, scan_news = true;
                }
                steps_tail = std::string(build_steps_tail(steps_tail));
            }
            scan->feed(follow ? got : bytes);
            if (follow) scan_fed = now_ns();
            if (in_place) scan->screen(shown);
            scan_hand_over();
        }
        if (!told.exchange(true)) wake();
    }

    // What the program writes, onto the screen; what the screen answers, back to it.
    void read_loop(std::stop_token stop) {
        const std::stop_callback woken(stop, [this] { nudge(); });
        if (serial && pump) return serial_far_loop(stop);
        if (serial) return serial_loop(stop);
        while (read_through(stop)) {}
    }
    // Until its output ends. True: it goes on from somewhere else (the file
    // followed again, the terminal its keeper left), to be read as before.
    bool read_through(std::stop_token stop) {
        if (!remote_dir.empty() && !std::exchange(started_again, false) && !start_remote(stop)) {
            status = 1;
            unstarted = true;
            ended = true;
            wake();
            return false;
        }
        if (starting && !start_kept(stop)) {
            joining = false;
            status = 1;
            unstarted = true;
            ended = true;
            wake();
            return false;
        }
        char buf[65536];
        bool first = true;
        while (!stop.stop_requested()) {
            // (What the program has not yet taken of what was written to it is offered again whenever it can.)
            const bool backed_up = backed.load();
            const int wi = in == out ? 0 : 1;
            pollfd p[3] = {{out, POLLIN, 0}, {wi && backed_up ? in.load() : -1, 0, 0}, {waker.fd(), POLLIN, 0}};  // (its end is said by its output's)
            if (backed_up) p[wi].events |= POLLOUT;
            // Until there is something, or the next thing is due: its thread sleeps while the program says nothing.
            constexpr u64 kQuietNs = 300'000'000ull;
            u64 due = follow && scan && scan_fed ? scan_fed + kQuietNs : ~0ull;
            {
                std::lock_guard lock(out_mu);
                if (!later.empty()) due = std::min(due, later.front().due);
            }
            const u64 now = now_ns();
            const int wait = due == ~0ull ? -1 : due <= now ? 0 : static_cast<int>(std::min<u64>((due - now) / 1'000'000ull + 1, 60'000));
            const int r = ::poll(p, 3, WakePipe::most(waker.fd(), wait));
            if (r < 0 && errno != EINTR) break;
            if (r > 0 && p[2].revents) waker.drain();
            send_due();
            if (follow && scan && scan_fed && now_ns() - scan_fed >= kQuietNs) {
                // (a followed file gone quiet: what its scan holds for lines after it handed over, as at a build's end; it may go on)
                scan_fed = 0;
                scan->finish(false);
                scan_hand_over();
                if (!told.exchange(true)) wake();
            }
            if (r <= 0) continue;
            if (backed_up && (p[wi].revents & (POLLOUT | POLLERR | POLLHUP))) flush_backlog();
            if (!(p[0].revents & ~POLLOUT)) continue;
            const ssize_t k = ::read(out, buf, sizeof buf);
            if (k > 0 && first && tty() >= 0) {
                // (The tab's size again, now the program has its terminal
                // open: a size set before that may not have held.)
                first = false;
                std::lock_guard lock(mu);
                size_told();  // (in pixels too: kitty's icat asks)
            }
            if (k > 0) {
                take(std::string_view(buf, static_cast<size_t>(k)), true);
            } else if (k == 0 || (errno != EAGAIN && errno != EINTR)) {
                break;  // (it has ended: a pseudo-terminal says EIO, a pipe its end)
            }
        }
        if (stop.stop_requested()) return false;
        if (scan) {
            scan->finish();
            if (crash) crash->finish();
            scan_hand_over();
        }
        int st = 0;
        if (conn) {
            while ((st = conn->wait(proc.id, 100)) == -2) {  // (as below: the tab closing is not held up)
                if (stop.stop_requested()) return false;
            }
            if (follow && st == -1 && follow_again(stop)) return true;  // (its connection went with tail: tail again from where it had got to, once it is back)
        } else if (has_kept) {
            st = kept->wait_end(stop);
            if (st == -2) return false;
            if (st == -1) {  // (its keeper was killed: its terminal is still here, and its program may be)
                has_kept = false;
                ::close(out);
                out = in = pty.fd;
                return true;
            }
        } else if (pty.pid > 0) {
            // (Looked at now and then: a program that outlives its terminal must not hold up closing the tab.)
            for (;;) {
                const pid_t r = ::waitpid(pty.pid, &st, WNOHANG);
                if (r == pty.pid) break;
                if (r < 0 && errno != EINTR) {
                    st = 0;
                    break;
                }
                if (stop.stop_requested()) return false;
                ::usleep(20'000);
            }
            st = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
        }
        status = let_go ? 0 : st;  // (done, however far it had come: its shell may not have been ready to be told so)
        ended = true;
        wake();
        return false;
    }

    // What tail wrote, as the terminal is to be fed it: up to sh's word of
    // where tail starts, nothing (what came before it, its errors, after
    // it); then the file's bytes, counted, each line's end as a terminal's.
    std::string follow_take(std::string_view got) {
        std::string head;
        if (follow_from == 0) {
            follow_said.append(got);
            static constexpr std::string_view kSays = "\x1b]1337;BlitFollow=";
            const size_t at = follow_said.find(kSays);
            const size_t bel = at == std::string::npos ? std::string::npos : follow_said.find('\a', at);
            if (bel == std::string::npos) {
                if (follow_said.size() < 4096) return {};
                follow_from = 1;  // (it never said: from the start, as far as is known)
                head.swap(follow_said);
            } else {
                const u64 from = std::strtoull(follow_said.c_str() + at + kSays.size(), nullptr, 10);
                follow_from = std::max<u64>(from, 1);
                follow_skip = follow_said.compare(bel - 2, 2, ";g") == 0;  // (sh's guess, part way into a line: that line left off; not a byte it was given, where it had got to)
                head = follow_said.substr(0, at);
                follow_said.erase(0, bel + 1);
                std::string rest;
                rest.swap(follow_said);
                return head + follow_bytes(rest);
            }
            return head;
        }
        return follow_bytes(got);
    }
    std::string follow_bytes(std::string_view b) {
        follow_read += b.size();
        if (follow_skip) {
            const size_t nl = b.find('\n');
            if (nl == std::string_view::npos) return {};
            b.remove_prefix(nl + 1);
            follow_skip = false;
        }
        std::string fed;
        fed.reserve(b.size() + b.size() / 16);
        for (const char c : b) {
            if (c == '\n' && !follow_cr) fed += '\r';
            fed += c;
            follow_cr = c == '\r';
        }
        return fed;
    }
    // Its connection went, and tail with it: said, and tail started there
    // again from the byte after the last read, once the connection is back.
    // False when the tab is closing.
    bool follow_again(std::stop_token& stop) {
        {
            std::lock_guard lock(mu);
            term.feed("\r\n\x1b[2m[connection to " + host + " lost: following again once it is back]\x1b[0m\r\n");
        }
        if (!told.exchange(true)) wake();
        {
            std::lock_guard lock(out_mu);
            if (in >= 0 && in != out) ::close(in);
            in = -1;
        }
        if (out >= 0) ::close(out);
        out = -1;
        {
            const std::shared_ptr<Remote> was = conn;  // (let go of outside the lock)
            std::lock_guard lock(mu);
            conn.reset();
            proc = {};
        }
        const u64 next = follow_from.load() + follow_read.load();
        follow_from = 0;
        follow_read = 0;
        follow_said.clear();
        if (remote_argv.size() >= 5) remote_argv[remote_argv.size() - 2] = std::to_string(std::max<u64>(next, 1));
        while (!stop.stop_requested() && !stopped) {
            if (start_remote(stop)) return started_again = true;
            for (int i = 0; i < 20 && !stop.stop_requested(); ++i) ::usleep(100'000);  // (tried again every two seconds)
        }
        return false;
    }

    // Bytes to the program (a key, a paste): what it takes now is written
    // now, the rest is kept for the reader's thread to hand over as it can,
    // so a long paste never holds up the one that draws.
    std::mutex out_mu;
    std::string backlog;
    size_t backlog_at = 0;
    std::string file;     // a file being sent (send_file), and how much of it has gone to the backlog:
    size_t file_at = 0;   // a piece at a time, each once there is nothing else to send
    std::unique_ptr<LinePace> pace;  // or one sent a line at a time (send_lines), and what it is called
    std::string pace_name;
    std::atomic<bool> backed{false};
    std::atomic<bool> starting{false};  // (one kept, until its program runs)
    std::string early;                  // and what was typed until then (out_mu)

    // The reader looks around again: there is something to write, or it is to stop.
    void nudge() {
        if (serial) serial->poke();
        else waker.poke();
    }

    void send(std::string_view s) {
        if (link) {  // (down its link: what it does not take now, its thread writes as it can)
            link->send(s);
            return;
        }
        if (serial) serial->sent(s, StreamTab::wall_ns());  // (kept with what came: the port as a sequence diagram)
        if (pump) return put(pump_escape(s));  // (a serial port on another machine: its pump takes each 0xFF doubled)
        put(s);
    }
    // (What goes to the program as it is: to a pump, what is asked of the port too.)
    void put(std::string_view s) {
        std::lock_guard lock(out_mu);  // (first: a serial port may be closed meanwhile, under it)
        const int fd = in;
        if (fd < 0 && starting && !ended) early.append(s);  // (it has not started yet)
        if (fd < 0 || ended) return;
        if (backlog_at < backlog.size()) {  // (what is waiting goes first, but for the rest of a file)
            backlog.append(s);
            return;
        }
        while (!s.empty()) {
            const ssize_t k = ::write(fd, s.data(), s.size());
            if (k > 0) {
                s.remove_prefix(static_cast<size_t>(k));
            } else if (k < 0 && errno == EINTR) {
                continue;
            } else if (k < 0 && errno == EAGAIN) {
                backlog.assign(s);
                backlog_at = 0;
                backed = true;
                nudge();
                return;
            } else {
                return;
            }
        }
    }

    // Bytes to send at a time of their own (the Returns after a paste to
    // Python's prompt: one that comes in the same read as the paste is taken
    // as part of it, and nothing runs). One with `after` waits until the
    // prompt has taken the paste, however busy its machine is: the paste's
    // end stands before the cursor, or the prompt has said something since
    // and gone quiet (one that draws it another way). A prompt that does
    // neither in 20 seconds is sent none: the paste is left there, to be
    // seen. One `asked` is sent only if the prompt then asks for
    // more: the cursor after a continuation prompt ("...:", "...") with
    // nothing on it. (IPython runs a whole block on one Return, Python's own
    // prompt and a block that ends indented want a second.) It is looked at
    // again a little later, for a few seconds at most (a console on another
    // machine answers a round trip later), while the program has said
    // nothing since the Return before it was sent, or the line is still the
    // paste's last; it is let go of only once what the program says has
    // stopped coming for a moment.
    struct Later {
        u64 due = 0;
        std::string bytes;
        bool asked = false;
        u32 looks = 0;
        u32 quiet = 0;  // (looks in a row that found nothing more said)
        u64 heard = 0;  // (as much as had been at the last look)
        std::string after;   // (the paste's end, as text_end() has it)
        u64 heard_then = 0;  // (as much as had been when it was pasted)
        bool more = false;   // (then one `asked`)
    };
    std::deque<Later> later;  // (out_mu) in time's order
    std::atomic<u64> heard = 0;  // (the reader's to change) bytes read from the program
    u64 returned = 0;  // (the reader's) as many when the last Later not asked was sent

    void send_later(Later l) {
        std::lock_guard lock(out_mu);
        const u64 due = l.due;
        later.insert(std::ranges::upper_bound(later, due, {}, &Later::due), std::move(l));
        nudge();
    }

    // 1: the cursor's line is a continuation prompt with nothing on it (but
    // IPython's indent for the next line); 0: one with the line the paste
    // ended with (not taken yet); -1: neither.
    int asks_for_more() {
        std::string row;
        {
            std::lock_guard lock(mu);
            row = term.row_text(term.cursor_row());
        }
        const size_t at = row.find_first_not_of(' ');
        if (at == std::string::npos || row.compare(at, 3, "...") != 0) return -1;
        size_t rest = at + 3;
        if (rest < row.size() && row[rest] == ':') ++rest;
        if (rest < row.size() && row[rest] != ' ') return -1;
        return row.find_first_not_of(' ', rest) == std::string::npos ? 1 : 0;
    }

    // The end of some text without what a prompt changes as it draws it: its
    // spaces and tabs, and the "\" Python's leaves where it wraps a line.
    static std::string text_end(std::string_view text) {
        constexpr size_t kMost = 16;
        std::string end;
        for (size_t i = text.size(); i-- > 0 && end.size() < kMost;)
            if (const char c = text[i]; static_cast<unsigned char>(c) > ' ' && c != '\\') end.push_back(c);
        std::ranges::reverse(end);
        return end;
    }

    // Whether the prompt has taken the paste a Return waits for (Later::after).
    bool took_paste(Later& l) {
        const u64 now = heard;
        l.quiet = now == l.heard ? l.quiet + 1 : 0;
        l.heard = now;
        if (now == l.heard_then) return false;  // (nothing said since)
        std::string before;
        {
            std::lock_guard lock(mu);
            if (!term.bracketed_paste()) {  // (what ran before still does)
                l.quiet = 0;
                return false;
            }
            const u32 row = term.cursor_row();
            if (row > 0) before = term.row_text(row - 1);
            before += term.row_text(row, term.cursor_col());
        }
        return text_end(before).ends_with(l.after) || l.quiet >= 5;
    }

    void send_due() {
        std::vector<Later> due;
        {
            std::lock_guard lock(out_mu);
            const u64 now = now_ns();
            while (!later.empty() && later.front().due <= now) {
                due.push_back(std::move(later.front()));
                later.pop_front();
            }
        }
        for (Later& d : due) {
            if (d.asked) {
                const int more = asks_for_more();
                d.quiet = heard == d.heard ? d.quiet + 1 : 0;
                d.heard = heard;
                const bool answered = heard != returned && d.quiet >= 2;  // (the Return's answer, all of it)
                if (more != 1 && (more == 0 || !answered) && ++d.looks < 100) {
                    d.due = now_ns() + 40'000'000ull;
                    send_later(std::move(d));
                }
                if (more != 1) continue;
            } else {
                if (!took_paste(d)) {
                    if (++d.looks < 500) {
                        d.due = now_ns() + 40'000'000ull;
                        send_later(std::move(d));
                    }
                    continue;
                }
                returned = heard;
                if (d.more) {
                    Later second;
                    second.due = now_ns() + 80'000'000ull, second.bytes = "\r", second.asked = true;
                    send_later(std::move(second));
                }
            }
            send(d.bytes);
        }
        if (!due.empty() && !returns_due() && !told.exchange(true)) wake();  // (more code may wait for this one's Return: flush_python)
    }

    bool returns_due() {
        std::lock_guard lock(out_mu);
        return !later.empty();
    }

    // A file to a serial port's device: what is typed meanwhile goes before
    // the rest of it, and the rest can be given up (file_stop).
    void send_file(std::string_view bytes) {
        {
            std::lock_guard lock(out_mu);
            if (in < 0 || ended) return;
            file.erase(0, file_at);
            file_at = 0;
            file.append(bytes);
        }
        flush_backlog();
        nudge();  // (the rest of it is the reader's to write)
    }
    // The same a line at a time (linepace.hpp). False: a file is being sent already.
    bool send_lines(const std::string& name, std::string_view text, const LineWait& wait) {
        const SerialConfig c = serial->config();
        const std::string ret = serial->return_bytes();
        {
            std::lock_guard lock(out_mu);
            if (in < 0 || ended) return true;
            if (pace || file_at < file.size()) return false;
            pace = std::make_unique<LinePace>(std::string(text), ret, wait, c.baud, 1u + c.data + (c.parity == 'N' ? 0u : 1u) + c.stop);
            pace_name = name;
        }
        flush_backlog();
        nudge();
        return true;
    }
    static int sooner(int a, int b) { return a < 0 ? b : b < 0 ? a : std::min(a, b); }
    int pace_ms() {
        std::lock_guard lock(out_mu);
        return pace ? pace->wait_ms(now_ns()) : -1;
    }
    void pace_heard(std::string_view bytes) {
        {
            std::lock_guard lock(out_mu);
            if (!pace) return;
            pace->heard(bytes);
        }
        pace_on();
    }
    // Its next line sent, if it is time; its end said, or that the device
    // did not show its prompt again, which the rest is not sent without.
    void pace_on() {
        std::string say;
        int level = 0;
        bool due = false;
        {
            std::lock_guard lock(out_mu);
            if (!pace) return;
            const std::string lines = std::to_string(pace->lines()) + (pace->lines() == 1 ? " line" : " lines");
            if (pace->late(now_ns())) {
                say = "Stopped sending " + pace_name + " after " + lines + ": no " + pace->prompt() + " came back in " + std::to_string(LinePace::kPromptMs / 1000) + " s";
                level = 1;
            } else if (pace->over()) {
                say = "Sent " + pace_name + ": " + lines;
            } else {
                due = pace->wait_ms(now_ns()) == 0;
            }
            if (!say.empty()) pace.reset();
        }
        if (!say.empty()) serial->tell(say, level);
        if (!say.empty() || due) flush_backlog();  // (or a file sent as it is, that waited for it)
    }
    // How much of it had not gone.
    size_t file_stop() {
        std::lock_guard lock(out_mu);
        const size_t left = file.size() - file_at + (pace ? pace->left() : 0);
        pace.reset();
        std::string().swap(file);
        file_at = 0;
        return left;
    }
    // (out_mu held) Its next piece, on its way (false: there is no more). Of
    // whole bytes as a pump takes them, so that a key between two breaks none.
    bool file_piece(std::string* went) {
        constexpr size_t kPiece = 256;  // (a quarter of a second at 9600 baud: the most a key waits)
        if (pace) {  // (a whole line, a key before it or after it: one in its middle would be part of what it says)
            pace->gone(now_ns());
            const std::string line = pace->next(now_ns());
            if (line.empty()) return false;
            backlog = pump ? pump_escape(line) : line;
            backlog_at = 0;
            went->append(line);
            return true;
        }
        if (file_at >= file.size()) return std::string().swap(file), file_at = 0, false;
        const std::string_view piece = std::string_view(file).substr(file_at, kPiece);
        file_at += piece.size();
        backlog = pump ? pump_escape(piece) : std::string(piece);
        backlog_at = 0;
        went->append(piece);
        return true;
    }
    void unsent_drop() {  // (out_mu held: whoever it was for has gone)
        backlog.clear();
        backlog_at = 0;
        std::string().swap(file);
        file_at = 0;
        pace.reset();
        backed = false;
    }

    void flush_backlog() {
        std::string went;  // (of a file: kept with what came, as what is typed is)
        flush_pieces(&went);
        if (serial && !went.empty()) serial->sent(went, StreamTab::wall_ns());
    }
    void flush_pieces(std::string* went) {
        std::lock_guard lock(out_mu);
        while (backlog_at < backlog.size() || file_piece(went)) {
            const ssize_t k = ::write(in, backlog.data() + backlog_at, backlog.size() - backlog_at);
            if (k > 0) {
                backlog_at += static_cast<size_t>(k);
            } else if (k < 0 && errno == EINTR) {
                continue;
            } else if (k < 0 && errno == EAGAIN) {
                backed = true;
                return;
            } else {
                return unsent_drop();  // it does not take input any more
            }
        }
        backlog.clear();  // (all of it gone; a file sent by lines may be waiting for its next)
        backlog_at = 0;
        backed = false;
    }
};

// ---------------------------------------------------------------- opening one

TermTabs::TermTabs(Host& host, Renderer& gpu) : host_(host), gpu_(gpu) {}

bool TermTabs::grid(int w, int h, int cw, int ch, u32* cols, u32* rows) {
    if (cw <= 0 || ch <= 0 || w < cw * 4 || h < ch * 2) return false;
    const int margin = cw / 2;
    *cols = static_cast<u32>(std::max(2, (w - 2 * margin) / cw));
    *rows = static_cast<u32>(std::max(1, h / ch));
    return true;
}

// What a command prints, read as a build's.
static void scan_for(TermView& v, bool remote) {
    const std::string& dir = v.dir;
    if (remote) {  // (on another machine, a round trip each: only those of MATLAB's errors)
        v.scan = std::make_unique<BuildScan>(dir);
        v.scan->look_with([](const std::string& p) { return fs_kind(p) == 1; });
        return;
    }
    // (A file is looked for there when a relative path could be from more than one folder, or is a bare name.)
    TermView* const tv = &v;
    v.scan = std::make_unique<BuildScan>(
        dir,
        [](const std::string& p) {
            struct stat st;
            return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
        },
        [tv](const std::string& name) {
            std::shared_ptr<const FileIndex> files;
            {
                std::lock_guard lock(tv->scan_mu);
                files = tv->scan_files;
            }
            if (!files) {
                files = Finder::walk(tv->dir, FinderOptions{}, nullptr, 0, &finder_hooks());
                std::lock_guard lock(tv->scan_mu);
                tv->scan_files = files;
            }
            return file_named(*files, name);
        });
}

// A terminal in `dir`: a shell there, or on the machine that folder is on.
// A hint shows dimmed on its first line, above what the shell writes.
std::shared_ptr<TermView> TermTabs::open(const Start& s, std::string* why) {
    const std::string& dir = s.dir;
    const std::string& command = s.command;
    const bool console = s.console;
    auto v = std::make_shared<TermView>();
    v->term.set_scrollback(host_.scrollback());
    std::string host, there;
    const bool remote = split_remote(dir, &host, &there);
    // A login shell, the user's own (there: the one ssh would start), with
    // UTF-8 text when nothing says which (a program started from the Dock
    // has no LANG).
    const std::string lang = remote ? "[ -z \"$LANG$LC_ALL$LC_CTYPE\" ] && LANG=C.UTF-8 && export LANG; "
                                    : "[ -z \"$LANG$LC_ALL$LC_CTYPE\" ] && LANG=en_US.UTF-8 && export LANG; ";
    std::vector<std::string> argv = {"/bin/sh", "-c", lang + "exec \"${SHELL:-/bin/sh}\" -l"};
    // (With blit's shell integration, where asked for: zsh, bash and fish
    // mark their prompts and commands.)
    if (s.integrate && command.empty() && !console) argv = shell_integration_argv(lang + "\n", remote ? std::string() : s.shell_dir);
#if BLIT_DEV
    if (const char* sh = SDL_getenv("BLIT_TERM_SHELL"); sh && *sh) argv = {"/bin/sh", "-c", lang + sh};  // (tests: a shell that is the same everywhere)
#endif
    // A build's: the command, run by the user's login shell (its PATH is a
    // terminal's, where a blit started from the Dock has little).
    // (The project's variables exported on its line, after the login
    // shell's files: a PATH they set is under the project's.)
    if (!command.empty()) {
        std::string after, before;
        const char* shell = std::getenv("SHELL");
        if (!(shell && std::string_view(shell).ends_with("fish"))) {  // (a POSIX shell's line: fish's PATH is a list)
            for (const std::string& d : s.path_after) after += ":" + sh_word(d);
            for (const std::string& d : s.path_before) before += sh_word(d) + ":";
        }
        argv = {"/bin/sh", "-c", lang + "exec \"${SHELL:-/bin/sh}\" -lc \"$1\"", "sh",
                project_env_exports(s.env) + (after.empty() && before.empty() ? std::string() : "export PATH=" + before + "\"$PATH\"" + after + "; ") + command};
    }
    // A follow-file tab's: tail, from the byte given, else from a line's start
    // in the file's last 64 KB (sh says which, first); the terminal's \n
    // left alone (stty -opost), so that its bytes are the file's.
    if (!s.follow.empty()) {
        static constexpr const char* kFollow =
            "stty -opost 2>/dev/null; o=$1; g=; "
            "if [ \"$o\" -le 0 ] 2>/dev/null; then n=$(wc -c <\"$2\" 2>/dev/null | tr -d ' '); n=${n:-0}; if [ \"$n\" -gt 65536 ]; then o=$((n - 65535)); g=';g'; else o=1; fi; fi; "
            "printf '\\033]1337;BlitFollow=%s%s\\007' \"$o\" \"$g\"; exec tail -c +\"$o\" -F -- \"$2\"";
        argv = {"/bin/sh", "-c", kFollow, "sh", std::to_string(s.follow_from), s.follow};
        v->follow = true;
        v->follow_path = s.follow;
    }
    v->keep = !command.empty() || v->follow;
    v->python = console;
    v->command = command;
    v->title = s.title;
    v->dir = dir;
    if (v->keep && !console) scan_for(*v, remote);
    if (v->scan) v->scan->use_matchers(s.matchers);  // (before its reader starts)
    if (v->scan) v->scan->use_command(command);
    if (v->scan && s.crash) v->crash = std::make_unique<CrashScan>(*s.crash);
    v->started_ns = now_ns();
    std::vector<std::string> env = {"TERM=xterm-256color", "COLORTERM=truecolor", "TERM_PROGRAM=blit"};
    if (command.empty()) env.insert(env.end(), s.env.begin(), s.env.end());  // (a shell's: what it starts has them)
    if (!remote) env.insert(env.end(), s.secret_env.begin(), s.secret_env.end());  // (a command's tokens: in its environment alone)
    const u32 rows = s.rows, cols = s.cols;
    if (remote) {  // (connected to, and the shell started, on the reader's thread)
        v->host = host;
        v->remote_dir = dir;
        v->remote_argv = argv;
        v->remote_login = command.empty() && !console && s.follow.empty() && std::getenv("BLIT_TERM_SHELL") == nullptr;
        v->remote_env = env;
    } else if (s.outlives) {  // (its keeper started, and joined, on the reader's thread)
        v->keep_with = program_path();
        v->keep_spec = std::make_unique<KeepSpec>(KeepSpec{argv, env, dir, cols, rows, command, s.title, s.root, s.idle_s});
        v->starting = true;
    } else {
        if (!pty_spawn(argv, dir, env, rows, cols, &v->pty, why)) return nullptr;
        v->running_ns = now_ns();
        v->in = v->out = v->pty.fd;
    }
    static const bool reader = (Term::set_picture_reader(read_picture), true);
    (void)reader;
    v->gpu = &gpu_;
    const TabLooks tl = host_.looks();
    {
        std::lock_guard lock(v->mu);
        v->term.resize(cols, rows);
        v->term.set_cell_px(static_cast<u32>(tl.font->cell_w()), static_cast<u32>(tl.font->cell_h()));
        if (!s.hint.empty()) v->term.feed("\x1b[2m" + s.hint + "\x1b[0m\r\n");  // (before the reader: the shell's first line comes after it)
    }
    TermView* raw = v.get();
    v->reader = jthread_start([raw](std::stop_token stop) { raw->read_loop(stop); });
    return v;
}

// A terminal that was kept running (termkeep.hpp), joined: what it wrote
// goes on its screen again, a command's read again for problems, and it is
// as any other from then on.
std::shared_ptr<TermView> TermTabs::open_kept(const KeptInfo& k, const Start& s) {
    auto v = std::make_shared<TermView>();
    v->term.set_scrollback(host_.scrollback());
    v->keep = !k.command.empty();
    v->command = k.command;
    v->title = k.title;
    v->dir = k.cwd;
    v->joins = v->joining = v->starting = true;
    v->keep_id = k.id;
    v->started_ns = now_ns() - k.ran_ms * 1'000'000;
    if (v->keep) {
        scan_for(*v, false);
        v->scan->use_matchers(s.matchers);
        v->scan->use_command(k.command);
        if (s.crash) v->crash = std::make_unique<CrashScan>(*s.crash);
    }
    static const bool reader = (Term::set_picture_reader(read_picture), true);
    (void)reader;
    v->gpu = &gpu_;
    const TabLooks tl = host_.looks();
    {
        std::lock_guard lock(v->mu);
        v->term.resize(s.cols, s.rows);
        v->term.set_cell_px(static_cast<u32>(tl.font->cell_w()), static_cast<u32>(tl.font->cell_h()));
    }
    TermView* raw = v.get();
    v->reader = jthread_start([raw](std::stop_token stop) { raw->read_loop(stop); });
    return v;
}

namespace {

// A serial tab's crash dumps decoded in place (crashscan.hpp, the embedded
// design's E7), on its port's reader, a line at a time: the decoded lines
// go under the dump's line, which the tab dims (CrashScan::take_line gives
// them plain), and the crashes are handed to the main thread with the
// problems (TermView::scanned, as a run's are), for the Problems tab
// under the tab's heading (term_sync).
struct SerialCrash final : SerialScan {
    CrashScan crash;
    TermView& v;
    SerialCrash(const CrashOptions& o, TermView& view) : crash(o), v(view) {}
    void line(std::string_view text, u64, std::vector<std::string>* add) override {
        crash.take_line(text, add);
        hand_over();
    }
    void gone() override {  // (a board that resets as it crashes: its dump is done)
        crash.finish();
        hand_over();
    }
    void hand_over() {
        if (crash.found().empty() && crash.cores().empty() && crash.flash_dumps().empty()) return;
        {
            std::lock_guard lock(v.scan_mu);
            for (std::string& c : crash.cores()) v.cores.push_back(std::move(c));
            v.flash_dumps.insert(v.flash_dumps.end(), crash.flash_dumps().begin(), crash.flash_dumps().end());
            for (BuildProblem& p : crash.found()) v.scanned.push_back(std::move(p));
        }
        crash.found().clear();
        crash.cores().clear();
        crash.flash_dumps().clear();
        v.scan_news = true;  // (the reader wakes the main thread once the line is drawn)
    }
};

}  // namespace

// A serial monitor's tab (serialtab.hpp): the device on the port, at that
// speed and framing, Return sending `ret`; its crash dumps decoded as
// `crash` says (lent: its port in use, waited for until it is given back).
std::shared_ptr<TermView> TermTabs::open_serial(const std::string& dir, const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash, bool lent) {
    auto v = std::make_shared<TermView>();
    v->term.set_scrollback(host_.scrollback());
    v->dir = dir;  // (Cmd+click on a place the device prints: from the project)
    v->started_ns = now_ns();
    v->serial = std::make_shared<SerialTab>(id, cfg, ret, v->mu, v->term, lent);
    v->pump = !id.host.empty();  // (on another machine: its agent opens it, serial_far_loop)
    v->serial->set_scan(std::make_unique<SerialCrash>(crash, *v));
    TermView* raw = v.get();
    v->serial->told = [raw] {
        if (!raw->told.exchange(true)) wake();
    };
    static const bool reader = (Term::set_picture_reader(read_picture), true);
    (void)reader;
    v->gpu = &gpu_;
    const TabLooks tl = host_.looks();
    {
        std::lock_guard lock(v->mu);
        v->term.resize(80, 24);
        v->term.set_cell_px(static_cast<u32>(tl.font->cell_w()), static_cast<u32>(tl.font->cell_h()));
    }
    v->reader = jthread_start([raw](std::stop_token stop) { raw->read_loop(stop); });
    return v;
}

// A board's stream's tab (linktab.hpp): an RTT channel, its semihosting
// output; its crash dumps decoded as a serial tab's are.
std::shared_ptr<TermView> TermTabs::open_link(const std::string& dir, LinkSpec spec, SerialReturn ret, const CrashOptions& crash) {
    auto v = std::make_shared<TermView>();
    v->term.set_scrollback(host_.scrollback());
    v->dir = dir;  // (Cmd+click on a place the board prints: from the project)
    v->started_ns = now_ns();
    v->link = std::make_shared<LinkTab>(std::move(spec), ret, v->mu, v->term);
    v->link->set_scan(std::make_unique<SerialCrash>(crash, *v));
    TermView* raw = v.get();
    v->link->told = [raw] {
        if (!raw->told.exchange(true)) wake();
    };
    static const bool reader = (Term::set_picture_reader(read_picture), true);
    (void)reader;
    v->gpu = &gpu_;
    const TabLooks tl = host_.looks();
    {
        std::lock_guard lock(v->mu);
        v->term.resize(80, 24);
        v->term.set_cell_px(static_cast<u32>(tl.font->cell_w()), static_cast<u32>(tl.font->cell_h()));
    }
    v->link->start();
    return v;
}

void TermTabs::set_doc(TermView& v, u64 doc) { v.doc = doc; }
u64 TermTabs::doc(const TermView& v) { return v.doc; }
const std::string& TermTabs::folder(const TermView& v) { return v.dir; }
const std::string& TermTabs::host(const TermView& v) { return v.host; }
std::shared_ptr<SerialTab> TermTabs::serial(const TermView& v) { return v.serial; }
std::shared_ptr<LinkTab> TermTabs::link(const TermView& v) { return v.link; }
std::shared_ptr<StreamTab> TermTabs::stream(const TermView& v) {
    if (v.serial) return v.serial;
    return v.link;
}
bool TermTabs::keep(const TermView& v) { return v.keep; }
bool TermTabs::python(const TermView& v) { return v.python; }
bool TermTabs::ended(const TermView& v) { return v.ended; }
u64 TermTabs::memory_bytes(TermView& v) {
    const std::lock_guard lock(v.mu);
    u64 cells = static_cast<u64>(v.term.cols()) * v.term.rows();
    for (size_t i = 0, n = v.term.history(); i < n; ++i) cells += v.term.history_line(i).capacity();
    return cells * sizeof(TermCell);
}
bool TermTabs::lasting(const TermView& v) {
    const std::shared_ptr<Remote> c = v.far();
    return (c && c->lasting()) || v.has_kept;
}
bool TermTabs::joined(const TermView& v) { return v.joins; }
std::string TermTabs::kept_id(const TermView& v) { return v.has_kept ? v.keep_id : std::string(); }
void TermTabs::kept_belongs(TermView& v, const std::string& root, u64 idle_s) {
    if (v.has_kept && !v.ended) v.kept->belongs(root, idle_s);
}
void TermTabs::stay(TermView& v) { v.stays = true; }
bool TermTabs::follow(const TermView& v) { return v.follow; }
bool TermTabs::esc_spare(TermView& v) {
    const std::lock_guard lock(v.mu);
    if (v.vi.on || v.selected) return false;
    if (v.ended || v.follow) return true;
    std::string what;
    return !v.keep && !busy_with(v, &what) && v.term.at_empty_prompt();
}
const std::string& TermTabs::follow_path(const TermView& v) { return v.follow_path; }

// Bytes to a terminal's program (a serial tab's device: a file sent to it),
// as typing goes: what it takes now, the rest as it can.
void TermTabs::send(TermView& v, std::string_view bytes) {
    v.scroll = 0;
    v.send(bytes);
}

// A file to a serial port's device, what is typed meanwhile before the rest
// of it; and the rest given up: how many bytes had not gone.
void TermTabs::send_file(TermView& v, std::string_view bytes) {
    v.scroll = 0;
    v.send_file(bytes);
}
bool TermTabs::send_lines(TermView& v, const std::string& name, std::string_view text, const LineWait& wait) {
    v.scroll = 0;
    return v.send_lines(name, text, wait);
}
size_t TermTabs::file_stop(TermView& v) { return v.file_stop(); }

// A command's program ended from here (the Run button's Stop): as Ctrl+C
// in a terminal would (the tool's own way to stop: a probe let go of), or
// killed when that was not enough. Its tab stays, with what it wrote, and
// says it was stopped when it has ended (say_ended).
void TermTabs::stop(TermView& v, bool hard) {
    if (v.ended) return;
    if (v.stream()) return void(v.file_stop());  // (a port has no program to end: the file being sent to it)
    v.stop_hard = hard;
    v.stopped = true;
    const int sig = hard ? SIGKILL : SIGINT;
    if (v.in >= 0) v.far_signal(sig);  // (there: once it has started, which `in` says)
    signal_group(v.pid(), sig);
}

// A command that only holds its terminal for someone else's program (the
// debugged one's), which has ended: it is done, not stopped or failed.
void TermTabs::let_go(TermView& v) {
    v.let_go = true;
    if (const i64 p = pid(v); p > 0) ::kill(static_cast<pid_t>(p), SIGTERM);
}

std::string TermTabs::process_folder(i64 pid) {
#if defined(__linux__)
    char buf[4096];
    const std::string link = "/proc/" + std::to_string(pid) + "/cwd";
    if (const ssize_t n = ::readlink(link.c_str(), buf, sizeof buf - 1); n > 0) return std::string(buf, static_cast<size_t>(n));
#elif defined(__APPLE__)
    proc_vnodepathinfo info{};
    if (::proc_pidinfo(static_cast<int>(pid), PROC_PIDVNODEPATHINFO, 0, &info, sizeof info) == static_cast<int>(sizeof info) && info.pvi_cdir.vip_path[0])
        return info.pvi_cdir.vip_path;
#else
    (void)pid;
#endif
    return {};
}

std::string TermTabs::cwd_now(TermView& v) {
    std::string prefix, there;
    if (std::string host; split_remote(v.dir, &host, &there)) prefix = v.dir.substr(0, v.dir.size() - there.size());
    {
        std::lock_guard lock(v.mu);
        if (!v.term.cwd().empty()) return prefix + v.term.cwd();  // (what the shell said, OSC 7)
    }
    if (v.pid() > 0 && !v.ended)  // (else where its shell is, as the system has it)
        if (std::string at = process_folder(v.pid()); !at.empty()) return at;
    return v.dir;
}

i64 TermTabs::pid(const TermView& v) { return !v.ended ? std::max<i64>(0, v.pid()) : 0; }

std::string TermTabs::tty(const TermView& v) {
    if (v.tty() < 0) return {};
    const char* name = ::ptsname(v.tty());
    return name ? name : "";
}

bool TermTabs::bell_new(TermView& v) { return !std::exchange(v.bell_said, true); }
void TermTabs::seen(TermView& v) { v.bell_said = false; }

// What the program has written, or that it has ended.
TermTabs::News TermTabs::sync(TermView& v) {
    News n;
    n.output = v.told.exchange(false);
    if (StreamTab* s = v.stream()) {  // (a serial monitor's, a board's stream's: named for its port and speed, what its reader has to say, and the crashes it found)
        n.monitor = true;
        n.notices = s->take_news();
        n.matches = s->take_matches();
        n.title = s->title();
        if (v.scan_news.exchange(false)) {
            std::lock_guard lock(v.scan_mu);
            n.found.swap(v.scanned);
            n.found_new = !n.found.empty();
            n.cores.swap(v.cores);
            n.flash_dumps.swap(v.flash_dumps);
        }
        return n;
    }
    if (!v.waiting.empty()) flush_python(v);  // (the console may take what was sent to it now)
    // What its programs asked for: the clipboard written (a scripted run's
    // own, with no system's), notifications said.
    {
        std::string clip;
        std::vector<TermNote> notes;
        {
            std::lock_guard lock(v.mu);
            n.clipboard = v.term.take_clipboard(&clip);
            notes = v.term.take_notes();
            if (!v.joining) {
                n.bell = v.term.bells() != v.bells_heard;
                if (v.term.commands_generation() != v.marks_heard)
                    for (const TermCommand& c : v.term.commands())
                        if (c.ended && c.id > v.ends_heard && c.took_ns()) n.done = {term_command_line(v.term, c), c.exit, c.took_ns()};
                v.news_taken();
            }
        }
        if (n.clipboard) host_.clipboard_from_program(clip);
        for (TermNote& t : notes) n.notes.emplace_back(std::move(t.title), std::move(t.body));
    }
    if (v.printed_news.exchange(false)) {
        std::lock_guard lock(v.scan_mu);
        n.printed.swap(v.printed);
    }
    n.sanitizer = v.sanitizer_news.exchange(false);
    if (v.follow) {  // (a follow-file tab's: the problems tail's lines showed, and its end; its name stays)
        n.follow = true;
        if (v.scan_news.exchange(false)) {
            std::lock_guard lock(v.scan_mu);
            n.found.swap(v.scanned);
            n.found_new = !n.found.empty();
            n.cores.swap(v.cores);
            n.flash_dumps.swap(v.flash_dumps);
        }
        n.ended = v.ended;
        n.status = v.status;
        return n;
    }
    if (v.scan && v.scan_news.exchange(false)) {  // problems the build reported (before it is seen to end: the last ones count)
        std::lock_guard lock(v.scan_mu);
        n.found.swap(v.scanned);
        n.found_new = !n.found.empty();
        n.cores.swap(v.cores);
            n.flash_dumps.swap(v.flash_dumps);
        n.results.swap(v.scan_results);
        if (std::exchange(v.scan_outcome_new, false)) n.outcome = v.scan_outcome;
        if (std::exchange(v.scan_progress_new, false)) n.progress = v.scan_progress;
        if (std::exchange(v.scan_steps_new, false)) n.steps = v.scan_steps;
    }
    // The tab's name: the program's title for itself, else the folder it is in.
    std::string title;
    {
        std::lock_guard lock(v.mu);
        title = !v.term.title().empty() ? v.term.title() : v.term.cwd();
    }
    if (!title.empty() && v.title.empty()) {
        // (A shell's "user@host:~/a/b/geo": the folder it is in, geo; the
        // machine is said by the tab's own host where it is another.)
        if (const size_t at = title.find('@'), colon = title.find(':'); at != std::string::npos && colon != std::string::npos && at < colon && title.find(' ') > colon) {
            std::string dir = title.substr(colon + 1);
            while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
            if (!dir.empty() && (dir.front() == '/' || dir.front() == '~')) title = dir == "~" ? dir : dir.substr(dir.find_last_of('/') + 1);
        } else if (title.front() == '/' || title.front() == '~') {  // (a folder: its name)
            std::string dir = title;
            while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
            if (dir != "~" && dir != "/") title = dir.substr(dir.find_last_of('/') + 1);
        }
        else if (title.find(' ') != std::string::npos && title.size() > 24) {
            // (A command line, as zsh's and bash's titles have it while it
            // runs: its last command's program and what it opens, "nvim
            // nums.txt", not the middle of the whole line.)
            std::string last = title;
            for (const char* sep : {"&&", "||", ";", "|"})
                if (const size_t cut = last.rfind(sep); cut != std::string::npos) last = last.substr(cut + std::strlen(sep));
            std::string shown;
            size_t words = 0;
            for (size_t pos = 0; pos < last.size() && words < 2;) {
                const size_t b = last.find_first_not_of(' ', pos);
                if (b == std::string::npos) break;
                const size_t e = std::min(last.find(' ', b), last.size());
                std::string w = last.substr(b, e - b);
                pos = e;
                if (words && w.starts_with('-')) continue;  // (its options left out)
                if (w.find('/') != std::string::npos && w.size() > 1) w = w.substr(w.find_last_of('/') + 1);
                if (w.empty()) continue;
                shown += (words++ ? " " : "") + w;
            }
            if (!shown.empty()) title = shown;
        }
        if (utf8_head(title, 60).size() < title.size()) title = "\xE2\x80\xA6" + std::string(utf8_tail(title, 59));
        n.title = v.host.empty() ? title : title + " (" + hop_label(v.host) + ")";
    }
    if (!v.ended) return n;
    n.ended = true;
    n.status = v.status;
    n.unstarted = v.unstarted;
    // (One on another machine whose connection went did not fail or exit: it is not known how it went.)
    n.lost = v.status == -1 && v.far();  // (-1: the connection went, or the agent there did, with what it ran)
    if (!v.end_missing) v.end_missing = missing_of(v);  // (once: its lines read through, and an offer to install said)
    n.missing = *v.end_missing;
    return n;
}

// Why a command that has ended could not do its work, where its output says
// that a program or a product is not there.
std::string TermTabs::missing_of(TermView& v) {
    std::string missing;
    // A command whose program the shell could not find (127): which, as the shell said, on which machine.
    if ((v.status == 127 || v.status == 126) && !v.command.empty() && !v.unstarted) {
        // (Its last lines whole, as the shell wrote them: in a narrow split
        // the shell's line wraps, and its start may have gone up into the
        // history.)
        TermLines got;
        lines(v, &got);
        std::string_view text = got.text;
        size_t from = text.size();
        for (int k = 0; k < 20 && from > 0; ++k) {  // (the start of the 20th line from the end)
            const size_t nl = text.rfind('\n', from - 1);
            from = nl == std::string_view::npos ? 0 : nl;
        }
        text.remove_prefix(from);
        // (A path is a file that is not there, or one that cannot be run:
        // said as that, with what to do where it is known.)
        auto shown = [&](const std::string& path) {
            std::string s = path;
            if (s.starts_with("./")) s.erase(0, 2);
            std::string dir = v.dir, host;
            if (std::string there; split_remote(dir, &host, &there)) dir = there;
            if (!dir.empty() && s.size() > dir.size() + 1 && s.starts_with(dir) && s[dir.size()] == '/') s.erase(0, dir.size() + 1);
            return s;
        };
        if (v.status == 127) {
            if (const std::string program = shell_not_found(text); program.find('/') != std::string::npos)
                missing = shown(program) + " is not there (not built yet?)";
            else if (!program.empty())
                missing = not_installed(program, v.host);
            else if (const std::string key = said_not_installed(text); !key.empty()) {  // (a command of blit's that looked for it first)
                missing_note(key, v.host);
                missing = not_installed_quiet(std::string_view(key).substr(0, key.find(kPythonNeedIn)), v.host);
            }
        } else if (const std::string file = shell_not_runnable(text); !file.empty()) {
            missing = shown(file) + " cannot be run (not executable" + (file.ends_with(".py") ? std::string("; a Python file runs with \"module\" or a shebang") : std::string()) + ")";
        }
    } else if (v.status > 0 && !v.command.empty() && !v.unstarted && (v.command.find("cmake") != std::string::npos || v.command.find("idf.py") != std::string::npos)) {
        // (CMake's configure that found no compiler, as a toolchain file's
        // arm-none-eabi-gcc: "The CMAKE_C_COMPILER:", its name, then "is not
        // a full path and was not found in the PATH.")
        TermLines got;
        lines(v, &got);
        const std::string_view text = got.text;
        if (IdfWanted w; idf_wanted(idf_lacks_tools(text, v.command), &w)) {  // (ESP-IDF's, for a chip its tools were not installed for)
            missing_note(idf_key(w), v.host);
            missing = "ESP-IDF's tools for " + idf_chip_words(w.target) + " are not installed on " + machine_name(v.host);
        } else if (const size_t said = text.rfind("is not a full path and was not found in the PATH"); said != std::string_view::npos)
            if (const size_t head = text.rfind("_COMPILER:", said); head != std::string_view::npos) {
                std::string_view name = text.substr(head + 10, said - head - 10);
                while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.remove_prefix(1);
                while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.remove_suffix(1);
                if (!name.empty() && name.find_first_of(" \t\n") == std::string_view::npos) missing = not_installed(name, v.host);
            }
    }
    // A MATLAB run that needed a product not installed ("'rigidBodyTree'
    // requires Robotics System Toolbox."): said, with Install (mpm) on it.
    if (missing.empty() && v.status > 0 && v.host.empty() && !v.unstarted) {
        TermLines got;
        lines(v, &got);
        std::string_view text = got.text;
        if (text.size() > 16384) text.remove_prefix(text.size() - 16384);
        if (text.find("' requires ") != std::string_view::npos)
            for (const std::string& p : matlab_missing_products(text)) {
                missing_note("matlab:" + p, "");
                if (missing.empty()) missing = not_installed_quiet(p, "");
            }
    }
    return missing;
}

// Its end on its screen: a command's, how it went and the time it took
// (status as the build takes it: a flash whose board went to run what was
// written before the tool's last question, which the tool calls a failure,
// is done, its exit code said); a shell's that did not exit well, how.
void TermTabs::say_ended(TermView& v, int status, const std::string& missing) {
    if (v.unstarted) return;  // (why is on the screen already)
    const bool lost = v.status == -1 && v.far();
    std::lock_guard lock(v.mu);
    if (v.follow) {
        v.term.feed("\r\n\x1b[2m[no longer followed: tail ended with code " + std::to_string(v.status.load()) + "]\x1b[0m");
        return;
    }
    if (!v.keep) {
        v.term.feed(lost               ? "\r\n\x1b[31m[connection to " + v.host + " lost]\x1b[0m"
                    : !missing.empty() ? "\r\n\x1b[31m[" + missing + "]\x1b[0m"
                                       : "\r\n\x1b[2m[exited with code " + std::to_string(v.status.load()) + "]\x1b[0m");
        return;
    }
    const std::string took = time_text(static_cast<double>(now_ns() - v.started_ns));
    const int exited = v.status.load();
    if (v.stopped)
        v.term.feed(std::string("\r\n\x1b[33m[stopped after ") + took + "]\x1b[0m");
    else
        v.term.feed(status == 0 && exited != 0 ? "\r\n\x1b[32m[done in " + std::string(took) + ", the board gone to run it: exit code " + std::to_string(exited) + "]\x1b[0m"
                    : status == 0      ? std::string("\r\n\x1b[32m[done in ") + took + "]\x1b[0m"
                    : lost             ? "\r\n\x1b[31m[connection to " + v.host + " lost after " + took + "]\x1b[0m"
                    : !missing.empty() ? "\r\n\x1b[31m[failed: " + missing + "]\x1b[0m"
                                       : "\r\n\x1b[31m[failed with " + std::to_string(exited) + " after " + took + "]\x1b[0m");
}

// Code to the console, as a paste (Python's own prompt, from 3.13, and
// IPython take one whole, indented as it is), and run. Kept until the
// console can take a paste, for a while after it starts.
void TermTabs::python_code(TermView& v, const std::string& code) {
    v.waiting += (v.waiting.empty() ? "" : "\n") + code;
    flush_python(v, true);
}

// `now`: as it is sent (not what waited since). What runs in a console whose
// prompt takes pastes takes none itself: code waits there until the prompt is
// back, unless something else asks at the time (a debugger's prompt, input()).
void TermTabs::flush_python(TermView& v, bool now) {
    // (Not while its machine is still connected to: there is no program to take it.)
    const u64 since = v.running_ns;
    if (v.waiting.empty() || v.ended || !since || v.returns_due()) return;  // (the code before it not run yet: after it)
    bool bracketed, asks;
    {
        std::lock_guard lock(v.mu);
        bracketed = v.term.bracketed_paste();
        asks = v.term.cursor_col() > 0;
    }
    v.takes_pastes = v.takes_pastes || bracketed;
    const bool late = v.takes_pastes ? now && asks : now_ns() - since > 5'000'000'000ull;  // (a Python that never asks for pastes: line by line)
    if (!bracketed && !late) return;
    std::string code = Term::paste_safe(v.waiting);  // (as a paste is: nothing in it ends the paste early)
    v.waiting.clear();
    std::string out;
    bool indented = false;  // (the last line in a block: a blank line ends it)
    size_t at = 0;
    while (at <= code.size()) {
        size_t nl = code.find('\n', at);
        if (nl == std::string::npos) nl = code.size();
        std::string_view line(code.data() + at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.find_first_not_of(" \t") == std::string_view::npos && !bracketed) continue;  // (line by line, a blank line would end a block early)
        indented = !line.empty() && (line[0] == ' ' || line[0] == '\t');
        if (!out.empty()) out += '\r';
        out += line;
    }
    v.scroll = 0;
    if (!bracketed) {
        v.send(out + (indented ? "\r\r" : "\r"));
    } else {
        // Each Return once the paste is taken (in a read of its own: with
        // the paste it would be part of it): one runs a line; more than one
        // line may want a second, on the empty line the first leaves, sent
        // only if the prompt asks for it (where none is wanted, it would
        // leave an empty prompt).
        const size_t last = out.rfind('\r');
        TermView::Later then;
        then.due = now_ns() + 40'000'000ull, then.bytes = "\r", then.more = last != std::string::npos;
        then.after = TermView::text_end(std::string_view(out).substr(last == std::string::npos ? 0 : last + 1));
        then.heard = then.heard_then = v.heard;
        v.send("\x1b[200~" + out + "\x1b[201~");
        v.send_later(std::move(then));
    }
}

// ---------------------------------------------------------------- what runs in one

namespace {

// A program in words, as it would have been typed: a script by its own
// name, not its interpreter's (node .../bin/npm run dev is "npm run dev").
std::string named(std::vector<std::string> argv) {
    auto base = [](const std::string& s) {
        std::string b = s.substr(s.find_last_of('/') == std::string::npos ? 0 : s.find_last_of('/') + 1);
        if (b.starts_with('-')) b.erase(0, 1);  // (a login shell's)
        return b;
    };
    static constexpr std::string_view kInterpreters[] = {"node", "nodejs", "python", "ruby", "perl", "php", "sh", "bash", "zsh", "dash", "ksh", "fish", "lua", "luajit"};
    if (argv.size() > 1 && !argv[1].starts_with('-')) {
        std::string first = base(argv[0]);
        if (first.starts_with("python")) first = "python";  // (python3, python3.12 ...)
        if (std::ranges::find(kInterpreters, first) != std::end(kInterpreters)) argv.erase(argv.begin());
    }
    if (argv.empty()) return {};
    std::string out = base(argv[0]);
    for (size_t i = 1; i < argv.size(); ++i) out += " " + argv[i];
    return fit_text(out, 48);
}

// Whether a terminal runs something besides its shell, and what, in
// words: a build's command until it ends; in a shell here, the program in
// the foreground (the one the terminal's keys go to). What a shell on
// another machine runs cannot be seen from here. `what` stays empty when
// the program's name cannot be read.
bool busy_with_(const TermView& v, std::string* what) {
    if (v.ended || v.follow) return false;  // (a follow-file tab's tail is no work of the user's: closing it asks nothing)
    if (v.keep) return *what = fit_text(v.command, 48), true;
    if (v.tty() < 0 || v.pid() <= 0) return false;
    const pid_t fg = ::tcgetpgrp(v.tty());
    if (fg <= 0 || fg == v.pid()) return false;
    *what = named(process_args(fg));
    return true;
}

}  // namespace

bool TermTabs::busy_with(const TermView& v, std::string* what) { return busy_with_(v, what); }
std::string TermTabs::process_words(i64 pid) { return named(process_args(static_cast<pid_t>(pid))); }

// ---------------------------------------------------------------- copy mode

// Copy mode (Ctrl+\ Ctrl+N, as Neovim's terminal has it, or "Copy mode in
// the terminal"): Vim's Normal mode over the lines the terminal keeps, its
// history and its screen, for moving, searching and yanking with Vim's
// keys while the program goes on below. The motions are a terminal's own
// (rows of cells, not a buffer's text), Vim's as near as rows allow: a
// row's end is a blank between words, and a line the width wrapped is two
// rows. Nothing typed reaches the program until i, a, q or Esc go back.
namespace {

// A row's cells (the history's, else the screen's), by its index from the
// oldest in the history; and how many of them hold something.
const TermCell* vi_cells(const Term& t, u64 i, u32* n) {
    const u64 hist = t.history();
    if (i < hist) {
        *n = static_cast<u32>(std::min<size_t>(t.history_line(i).size(), t.cols()));
        return t.history_line(i).data();
    }
    *n = t.cols();
    return &t.at(static_cast<u32>(std::min<u64>(i - hist, t.rows() - 1)), 0);
}

u32 vi_len(const Term& t, u64 i) {
    u32 n = 0;
    const TermCell* c = vi_cells(t, i, &n);
    while (n > 0 && (c[n - 1].cp == ' ' || c[n - 1].cp == 0 || (c[n - 1].attr & TermCell::kHidden))) --n;
    return n;
}

int vi_class(u32 cp) {
    if (cp == ' ' || cp == 0 || cp == '\t') return 0;
    if (cp >= 0x80 || std::isalnum(static_cast<int>(cp)) || cp == '_') return 1;
    return 2;
}

struct ViPos {
    u64 i = 0;
    u32 c = 0;
};

// Its rows, and steps along them a cell at a time (a row's end, one past its
// last character, a blank of its own; the right half of a wide character
// stepped over).
struct ViRows {
    const Term& t;
    u64 count() const { return t.history() + t.rows(); }
    int cls(ViPos p) const {
        u32 n = 0;
        const TermCell* c = vi_cells(t, p.i, &n);
        if (p.c >= vi_len(t, p.i)) return 0;
        u32 at = p.c;
        if ((c[at].attr & TermCell::kWideTail) && at > 0) --at;
        return vi_class(c[at].cp & kTermCpMask);
    }
    bool tail(ViPos p) const {
        u32 n = 0;
        const TermCell* c = vi_cells(t, p.i, &n);
        return p.c < n && (c[p.c].attr & TermCell::kWideTail);
    }
    bool next(ViPos& p) const {
        if (p.c < vi_len(t, p.i)) {
            ++p.c;
            if (tail(p)) ++p.c;
            p.c = std::min(p.c, vi_len(t, p.i));
            return true;
        }
        if (p.i + 1 >= count()) return false;
        ++p.i, p.c = 0;
        return true;
    }
    bool prev(ViPos& p) const {
        if (p.c > 0) {
            --p.c;
            if (tail(p) && p.c > 0) --p.c;
            return true;
        }
        if (p.i == 0) return false;
        --p.i, p.c = vi_len(t, p.i);
        return true;
    }
};

// The text of a row, and the column each byte of it is in.
std::string vi_row_text(const Term& t, u64 i, std::vector<u32>* col_of) {
    std::string s;
    col_of->clear();
    u32 n = 0;
    const TermCell* c = vi_cells(t, i, &n);
    for (u32 k = 0; k < n; ++k) {
        if (c[k].attr & TermCell::kWideTail) continue;
        if ((c[k].attr & TermCell::kHidden) || (c[k].cp & kTermCpMask) < 0x20) s += ' ';
        else term_append_utf8(&s, c[k].cp);  // (with its marks)
        col_of->resize(s.size(), k);
    }
    return s;
}

// Where a pattern is in a row from byte `from` (the last before `before`,
// going up), as Vim's smartcase finds it: either case, unless it has a
// capital. npos: not there.
size_t vi_find(const std::string& row, const std::string& pattern, size_t from, size_t before, bool back) {
    bool exact = false;
    for (const char ch : pattern) exact |= std::isupper(static_cast<unsigned char>(ch)) != 0;
    auto low = [&](std::string s) {
        if (!exact)
            for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    };
    const std::string r = low(row), p = low(pattern);
    if (p.empty()) return std::string::npos;
    if (!back) return r.find(p, from);
    if (before == 0) return std::string::npos;
    return r.rfind(p, before - 1);
}

}  // namespace

// (v.mu held.) The line counted from the first the terminal ever had, of
// the row with this index; and back.
static u64 vi_gone(const Term& t) { return t.alt_screen() ? 0 : t.lines_gone(); }
static u64 vi_index(const Term& t, u64 line) {
    const u64 gone = vi_gone(t), n = t.history() + t.rows();
    return line < gone ? 0 : std::min(line - gone, n - 1);
}

// (v.mu held.) The view kept on the cursor, the selection on what visual
// mode has, and the view scrolled to the view's top line.
static void vi_settle(TermView& v) {
    v.hold();
    TermView::Vi& m = v.vi;
    const Term& t = v.term;
    const u64 gone = vi_gone(t), rows = t.rows();
    const u64 at = vi_index(t, m.line);
    m.line = gone + at;
    m.col = std::min(m.col, std::max<u32>(vi_len(t, at), 1) - 1);
    v.show_index(at);  // (gone to in a fold, a match in it: the fold opens, as Vim's do)
    const u64 deep = v.deep(), place = v.blocks.places(at);
    u64 top = v.blocks.places(vi_index(t, m.top));
    if (place < top) top = place;
    if (place >= top + rows) top = place + 1 - rows;
    top = std::min(top, deep);  // (the screen's top row is the lowest the view's top goes)
    m.top = gone + v.blocks.index(top);
    v.scroll = deep - top;
    if (m.visual) {
        const u64 a = vi_index(t, m.vline);
        ViPos p0{a, m.vcol}, p1{at, m.col};
        if (p1.i < p0.i || (p1.i == p0.i && p1.c < p0.c)) std::swap(p0, p1);
        v.selected = true;
        v.sel_line0 = p0.i, v.sel_line1 = p1.i;
        v.sel_col0 = m.visual == 2 ? 0 : p0.c;
        v.sel_col1 = m.visual == 2 ? t.cols() : p1.c + 1;
    }
    v.placed();
    ++m.gen;
}

// (v.mu held.) The row `by` rows down (up, less than 0) of those shown, as
// far as there are any: a fold is stepped over.
static u64 vi_step(TermView& v, u64 index, i64 by) {
    v.blocks.update(v.term);
    const i64 last = static_cast<i64>(v.blocks.count()) - 1;
    return v.blocks.index(static_cast<u64>(std::clamp<i64>(static_cast<i64>(v.blocks.places(index)) + by, 0, last)));
}

void TermTabs::vi_enter(TermView& v) {
    std::lock_guard lock(v.mu);
    v.hold();
    TermView::Vi& m = v.vi;
    const Term& t = v.term;
    const u64 gone = vi_gone(t), hist = t.history();
    m = TermView::Vi{};
    m.on = true;
    // The cursor where the view shows the terminal's: on the screen at its
    // cursor, in the history at the view's bottom row.
    const u64 top = v.blocks.index(v.top_place());
    m.top = gone + top;
    m.line = gone + (v.scroll ? vi_step(v, top, t.rows() - 1) : hist + t.cursor_row());
    m.col = v.scroll ? 0 : t.cursor_col();
    m.want = m.col;
    v.selected = false;
    vi_settle(v);
}

void TermTabs::vi_leave(TermView& v) {
    if (!v.vi.on) return;
    v.vi.on = false;
    v.vi.visual = 0;
    ++v.vi.gen;
    v.selected = false;
    v.scroll = 0;
}

// The status row copy mode draws over the view's last: its mode, or the
// search being typed, and a message; and where the cursor is of the lines.
static std::string vi_status(const TermView& v, std::string* right) {
    const TermView::Vi& m = v.vi;
    const Term& t = v.term;
    const u64 n = t.history() + t.rows();
    *right = std::to_string(vi_index(t, m.line) + 1) + "/" + std::to_string(n);
    if (m.prompt) return (m.back ? "?" : "/") + m.typed;
    std::string s = m.visual == 2 ? "COPY: VISUAL LINE" : m.visual ? "COPY: VISUAL" : "COPY";
    if (!m.said.empty()) s += "  " + m.said;
    return s;
}

// ---------------------------------------------------------------- commands as blocks (v.mu held)

// The command asked about: in copy mode the one the cursor is in, else the
// one gone to last, else the last that printed (one that has ended before
// one that runs). -1, and why: none.
static i64 block_at(const TermView& v, std::string* why) {
    const Term& t = v.term;
    const std::deque<TermCommand>& cmds = t.commands();
    if (t.alt_screen()) return *why = "A full-screen program is in front", -1;
    if (cmds.empty()) return *why = t.marked() ? "No command is kept" : "The shell marks no commands (blit's shell integration, or the shell's own)", -1;
    if (v.vi.on) {
        for (size_t i = cmds.size(); i-- > 0;)
            if (cmds[i].prompt <= v.vi.line) return static_cast<i64>(i);
        return *why = "The cursor is in no command", -1;
    }
    if (v.chosen >= 0 && static_cast<size_t>(v.chosen) < cmds.size() && cmds[static_cast<size_t>(v.chosen)].prompt == v.chosen_line) return v.chosen;
    u64 a = 0, b = 0;
    for (const bool ended : {true, false})
        for (size_t i = cmds.size(); i-- > 0;)
            if (cmds[i].ended == ended && term_output_rows(t, i, &a, &b)) return static_cast<i64>(i);
    return *why = "No command has printed anything", -1;
}

// A change of what is folded, the row with this index kept where it is in
// the view (copy mode's cursor with it, brought out of what is folded now);
// a view at the end stays there, unless what was folded is to be seen.
static void blocks_change(TermView& v, u64 keep, bool opens, const std::function<void()>& change) {
    v.hold();
    const i64 row = v.index_row(keep);
    const bool at_end = v.scroll == 0;
    change();
    v.blocks.update(v.term);
    if (!v.vi.on && at_end && !opens) return;
    const u64 deep = v.deep(), place = v.blocks.places(keep);
    const u64 above = static_cast<u64>(std::clamp<i64>(row, 0, static_cast<i64>(v.term.rows()) - 1));
    v.scroll = deep - std::min(place > above ? place - above : 0, deep);
    if (v.vi.on) {
        const u64 gone = vi_gone(v.term);
        if (v.blocks.hidden(vi_index(v.term, v.vi.line))) v.vi.line = gone + keep, v.vi.col = 0;
        v.vi.top = gone + v.blocks.index(deep - v.scroll);
    }
    v.placed();
}

// Folded (how 1), opened (-1), or the other of what it is (0).
static bool block_fold_one(TermView& v, size_t which, int how, std::string* why) {
    const Term& t = v.term;
    const u64 id = t.commands()[which].id;
    u64 a = 0, b = 0;
    if (!term_head_rows(t, which, &a, &b)) return *why = "That command has gone from the history", false;
    const bool folded = v.blocks.find(id) != nullptr;
    if (how == 0) how = folded ? -1 : 1;
    if (how < 0) {
        blocks_change(v, a, true, [&] { v.blocks.open(id); });
        return true;
    }
    if (u64 x = 0, y = 0; !term_output_rows(t, which, &x, &y)) return *why = "That command printed nothing", false;
    blocks_change(v, a, false, [&] { v.blocks.fold(id); });
    return true;
}

static bool block_fold(TermView& v, int how, std::string* why) {
    const i64 which = block_at(v, why);
    return which >= 0 && block_fold_one(v, static_cast<size_t>(which), how, why);
}

// Every output of more than `over` rows, of a command that has ended,
// folded: how many were.
static u64 blocks_fold_long(TermView& v, u64 over) {
    const Term& t = v.term;
    u64 n = 0;
    v.blocks.update(t);
    const u64 keep = v.vi.on ? vi_index(t, v.vi.line) : v.blocks.index(v.top_place());
    u64 head = keep;
    std::vector<u64> ids;
    for (size_t i = 0; i < t.commands().size(); ++i) {
        const TermCommand& c = t.commands()[i];
        u64 a = 0, b = 0;
        if (!c.ended || !term_output_rows(t, i, &a, &b) || b - a <= over || v.blocks.find(c.id)) continue;
        ids.push_back(c.id), ++n;
        if (keep >= a && keep < b && term_head_rows(t, i, &a, &b)) head = a;
    }
    if (n) blocks_change(v, head, false, [&] { for (const u64 id : ids) v.blocks.fold(id); });
    return n;
}

// A search for the pattern from the cursor (n: the same way; N: the other),
// round past the end; said in the status row when there is none.
static void vi_search(TermView& v, bool back) {
    TermView::Vi& m = v.vi;
    const Term& t = v.term;
    if (m.pattern.empty()) {
        m.said = "No pattern yet";
        return;
    }
    const u64 n = t.history() + t.rows(), at = vi_index(t, m.line);
    std::vector<u32> col_of;
    for (u64 k = 0; k <= n; ++k) {
        const u64 i = back ? (at + n - k) % n : (at + k) % n;
        const std::string row = vi_row_text(t, i, &col_of);
        const auto byte = static_cast<size_t>(std::ranges::lower_bound(col_of, m.col) - col_of.begin());  // (the cursor's, on its row)
        size_t from = 0, before = row.size();
        if (k == 0 && back) {
            before = byte;
        } else if (k == 0) {  // (after the cursor's character)
            from = std::min(byte + 1, row.size());
            while (from < row.size() && (static_cast<unsigned char>(row[from]) & 0xC0) == 0x80) ++from;
        }
        const size_t hit = vi_find(row, m.pattern, from, before, back);
        if (hit == std::string::npos) continue;
        if (k == n && (back ? hit < byte : hit > byte)) continue;  // (round to the cursor's row again: only the part not looked at)
        m.line = vi_gone(t) + i;
        m.col = hit < col_of.size() ? col_of[hit] : 0;
        m.want = m.col;
        m.said = k == 0 || (back ? i < at : i > at) ? std::string() : back ? "search hit TOP, continuing at BOTTOM" : "search hit BOTTOM, continuing at TOP";
        return;
    }
    m.said = "Pattern not found: " + m.pattern;
}

// A key that is not text in copy mode: Esc, Return, Backspace, the arrows,
// the pages, Ctrl's (U, D, B, F, E, Y, C).
TermTabs::Key TermTabs::vi_key(TermView& v, const SDL_KeyboardEvent& k) {
    const bool ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT;
    if (ctrl && k.key == SDLK_TAB) return Key::kNotMine;
    bool yank = false;
    {
        std::lock_guard lock(v.mu);
        TermView::Vi& m = v.vi;
        const Term& t = v.term;
        const u64 rows = t.rows();
        if (m.prompt) {
            if (k.key == SDLK_ESCAPE || (ctrl && k.key == SDLK_C)) {
                m.prompt = false;
            } else if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
                m.prompt = false;
                if (!m.typed.empty()) m.pattern = m.typed, m.pattern_back = m.back;
                vi_search(v, m.pattern_back);
            } else if (k.key == SDLK_BACKSPACE) {
                if (m.typed.empty()) m.prompt = false;
                while (!m.typed.empty() && (static_cast<unsigned char>(m.typed.back()) & 0xC0) == 0x80) m.typed.pop_back();
                if (!m.typed.empty()) m.typed.pop_back();
            } else {
                return Key::kTook;  // (its text comes)
            }
            vi_settle(v);
            return Key::kChanged;
        }
        auto down = [&](i64 by) {
            m.line = vi_gone(t) + vi_step(v, vi_index(t, m.line), by);
            m.col = m.want;
        };
        auto view = [&](i64 by) {  // (the view and the cursor together, by rows)
            m.top = vi_gone(t) + vi_step(v, vi_index(t, m.top), by);  // (no lower than the screen's top: vi_settle)
            down(by);
        };
        m.said.clear();
        m.pending.clear();
        const i64 half = static_cast<i64>(std::max<u64>(rows / 2, 1)), page = static_cast<i64>(std::max<u64>(rows - 2, 1));
        if (k.key == SDLK_ESCAPE || (ctrl && k.key == SDLK_C)) {
            if (m.visual) {
                m.visual = 0;
                v.selected = false;
            } else {
                vi_leave(v);
                return Key::kChanged;
            }
        } else if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
            if (m.visual) yank = true;
            else down(1);
        } else if (ctrl && !alt && k.key == SDLK_U) {
            view(-half);
        } else if (ctrl && !alt && k.key == SDLK_D) {
            view(half);
        } else if ((ctrl && !alt && k.key == SDLK_B) || k.key == SDLK_PAGEUP) {
            view(-page);
        } else if ((ctrl && !alt && k.key == SDLK_F) || k.key == SDLK_PAGEDOWN) {
            view(page);
        } else if (ctrl && !alt && k.key == SDLK_Y) {
            m.top = vi_gone(t) + vi_step(v, vi_index(t, m.top), -1);
            if (v.blocks.places(vi_index(t, m.line)) >= v.blocks.places(vi_index(t, m.top)) + rows) down(-1);
        } else if (ctrl && !alt && k.key == SDLK_E) {
            if (v.blocks.places(vi_index(t, m.top)) < v.deep()) m.top = vi_gone(t) + vi_step(v, vi_index(t, m.top), 1);
            if (vi_index(t, m.line) < vi_index(t, m.top)) down(1);
        } else if (k.key == SDLK_UP || k.key == SDLK_DOWN) {
            down(k.key == SDLK_UP ? -1 : 1);
        } else if (k.key == SDLK_LEFT) {
            if (m.col > 0) --m.col;
            m.want = m.col;
        } else if (k.key == SDLK_RIGHT) {
            ++m.col;
            m.col = std::min(m.col, std::max<u32>(vi_len(t, vi_index(t, m.line)), 1) - 1);
            m.want = m.col;
        } else if (k.key == SDLK_HOME || k.key == SDLK_END) {
            m.col = k.key == SDLK_HOME ? 0 : std::max<u32>(vi_len(t, vi_index(t, m.line)), 1) - 1;
            m.want = k.key == SDLK_HOME ? 0 : ~0u;
        } else {
            return Key::kTook;  // (its text comes, or it is nothing here: nothing reaches the program)
        }
        if (v.vi.on) vi_settle(v);
    }
    if (yank) vi_yank(v);
    return Key::kChanged;
}

// What visual mode has (else whole lines from the cursor's, `lines` of
// them) to the clipboard; visual mode ends.
void TermTabs::vi_yank(TermView& v, u64 lines) {
    {
        std::lock_guard lock(v.mu);
        TermView::Vi& m = v.vi;
        const Term& t = v.term;
        v.hold();
        if (!m.visual) {
            const u64 at = vi_index(t, m.line), n = t.history() + t.rows();
            v.selected = true;
            v.sel_line0 = at, v.sel_line1 = std::min(at + std::max<u64>(lines, 1), n) - 1;
            v.sel_col0 = 0, v.sel_col1 = t.cols();
        }
    }
    copy(v);
    std::lock_guard lock(v.mu);
    v.hold();
    TermView::Vi& m = v.vi;
    const u64 n = v.sel_line1 - v.sel_line0 + 1;
    m.said = n > 1 ? std::to_string(n) + " lines yanked" : "yanked";
    if (m.visual) {  // (the cursor to the selection's start, as Vim's y leaves it)
        m.line = vi_gone(v.term) + v.sel_line0;
        if (m.visual == 1) m.col = v.sel_col0;
    }
    m.visual = 0;
    v.selected = false;
    m.want = m.col;
    vi_settle(v);
}

// Text typed in copy mode: the search being typed, else Vim's keys.
void TermTabs::vi_text(TermView& v, const char* text) {
    u64 yank_lines = 0;
    bool yank = false, leave = false, open = false;
    u64 open_line = 0;
    u32 open_col = 0;
    {
        std::lock_guard lock(v.mu);
        TermView::Vi& m = v.vi;
        const Term& t = v.term;
        if (m.prompt) {
            m.typed += text;
            vi_settle(v);
            return;
        }
        const ViRows r{t};
        const u64 n = r.count(), rows = t.rows();
        const char ch = text[0] && !text[1] ? text[0] : 0;
        m.said.clear();
        // A count before a motion (0 alone is a motion).
        if (ch >= '1' && ch <= '9' && m.pending.find_first_not_of("0123456789") == std::string::npos) {
            m.pending += ch;
            ++m.gen;
            return;
        }
        if (ch == '0' && !m.pending.empty() && m.pending.find_first_not_of("0123456789") == std::string::npos) {
            m.pending += ch;
            ++m.gen;
            return;
        }
        const size_t digits = m.pending.find_first_not_of("0123456789");
        const std::string count_s = m.pending.substr(0, digits == std::string::npos ? m.pending.size() : digits);
        const std::string before = digits == std::string::npos ? std::string() : m.pending.substr(digits);
        const u64 count = count_s.empty() ? 1 : std::min<u64>(std::strtoull(count_s.c_str(), nullptr, 10), 1'000'000);
        const bool counted = !count_s.empty();
        m.pending.clear();
        ViPos p{vi_index(t, m.line), m.col};
        auto put = [&](ViPos q, bool keep_want = false) {
            m.line = vi_gone(t) + q.i;
            m.col = q.c;
            if (!keep_want) m.want = q.c;
        };
        auto down = [&](i64 by) {
            m.line = vi_gone(t) + vi_step(v, p.i, by);
            m.col = m.want;
        };
        auto go = [&](u64 index) {
            m.line = vi_gone(t) + std::min(index, n - 1);
            m.col = m.want;
        };
        auto in_view = [&](u64 row) { go(vi_step(v, vi_index(t, m.top), static_cast<i64>(row))); };
        auto last_line = [&] {  // (G: the last row with something on it, or the cursor's)
            u64 l = t.history() + (t.alt_screen() ? t.rows() - 1 : t.cursor_row());
            for (u64 i = n; i-- > l + 1;)
                if (vi_len(t, i)) return i;
            return l;
        };
        if (before == "g") {
            if (ch == 'g') {
                go(counted ? count - 1 : 0);
                m.col = 0, m.want = 0;
            } else if (ch == 'e') {
                for (u64 k = 0; k < count; ++k) {
                    r.prev(p);
                    while (r.cls(p) == 0 && r.prev(p)) {}
                }
                put(p);
            } else if (ch == 'f' || ch == 'F' || ch == 'x') {  // (Vim's keys for the file, and the address, under the cursor)
                open = true, open_line = p.i, open_col = p.c;
            }
        } else if (before == "y") {
            if (ch == 'y') yank = true, yank_lines = count;
        } else if (before == "z") {  // (Vim's keys for folds: the output of the command the cursor is in, or every one)
            if (ch == 'a' || ch == 'c' || ch == 'o') {
                std::string why;
                if (!block_fold(v, ch == 'a' ? 0 : ch == 'c' ? 1 : -1, &why)) m.said = why;
            } else if (ch == 'M') {
                const u64 folded = blocks_fold_long(v, 1);
                if (!folded) m.said = "no output to fold";
            } else if (ch == 'R') {
                v.blocks.open_all();
            }
        } else {
            switch (ch) {
                case 'h': p.c = p.c > count ? p.c - static_cast<u32>(count) : 0; put(p); break;
                case 'l': p.c = std::min<u32>(p.c + static_cast<u32>(count), std::max<u32>(vi_len(t, p.i), 1) - 1); put(p); break;
                case 'j': down(static_cast<i64>(count)); break;
                case 'k': down(-static_cast<i64>(count)); break;
                case '0': p.c = 0; put(p); break;
                case '^': {
                    u32 nn = 0;
                    const TermCell* c = vi_cells(t, p.i, &nn);
                    p.c = 0;
                    while (p.c < vi_len(t, p.i) && vi_class(c[p.c].cp & kTermCpMask) == 0) ++p.c;
                    put(p);
                    break;
                }
                case '$': p.c = std::max<u32>(vi_len(t, p.i), 1) - 1; put(p); m.want = ~0u; break;
                case 'w':
                case 'W':
                    for (u64 k = 0; k < count; ++k) {
                        const int c0 = r.cls(p);
                        if (c0) while (r.next(p) && (ch == 'W' ? r.cls(p) != 0 : r.cls(p) == c0)) {}
                        while (r.cls(p) == 0 && r.next(p)) {}
                    }
                    put(p);
                    break;
                case 'b':
                case 'B':
                    for (u64 k = 0; k < count; ++k) {
                        r.prev(p);
                        while (r.cls(p) == 0 && r.prev(p)) {}
                        const int c0 = r.cls(p);
                        for (ViPos q = p; r.prev(q) && (ch == 'B' ? r.cls(q) != 0 : r.cls(q) == c0);) p = q;
                    }
                    put(p);
                    break;
                case 'e':
                case 'E':
                    for (u64 k = 0; k < count; ++k) {
                        r.next(p);
                        while (r.cls(p) == 0 && r.next(p)) {}
                        const int c0 = r.cls(p);
                        for (ViPos q = p; r.next(q) && (ch == 'E' ? r.cls(q) != 0 : r.cls(q) == c0);) p = q;
                    }
                    put(p);
                    break;
                case 'G': go(counted ? count - 1 : last_line()); break;
                case 'H': in_view(0); break;
                case 'M': in_view(rows / 2); break;
                case 'L': in_view(rows - 1); break;
                case 'g':
                case 'y':
                case 'z':
                    if (ch == 'y' && m.visual) {
                        yank = true;
                        break;
                    }
                    m.pending = count_s + ch;
                    break;
                case 'Y': yank = true, yank_lines = count; break;
                case 'v':
                case 'V':
                    if (m.visual == (ch == 'v' ? 1 : 2)) {
                        m.visual = 0;
                        v.selected = false;
                    } else {
                        if (!m.visual) m.vline = m.line, m.vcol = m.col;
                        m.visual = ch == 'v' ? 1 : 2;
                    }
                    break;
                case 'o':
                    if (m.visual) std::swap(m.line, m.vline), std::swap(m.col, m.vcol), m.want = m.col;
                    break;
                case '/':
                case '?':
                    m.prompt = true;
                    m.back = ch == '?';
                    m.typed.clear();
                    break;
                case 'n':
                case 'N': vi_search(v, ch == 'N' ? !m.pattern_back : m.pattern_back); break;
                case 'i':
                case 'a':
                case 'I':
                case 'A':
                case 'q': leave = true; break;
                default: break;
            }
        }
        if (!leave) vi_settle(v);
    }
    if (leave) {
        std::lock_guard lock(v.mu);
        vi_leave(v);
    }
    if (yank) vi_yank(v, yank_lines);
    if (open && !go_place(v, open_line, open_col)) {
        std::lock_guard lock(v.mu);
        v.vi.said = "no file or link under the cursor";
        ++v.vi.gen;
    }
}

// ---------------------------------------------------------------- drawing

namespace {

void rgb_of(u32 c, float out[4]) {
    out[0] = static_cast<float>((c >> 16) & 0xFF) / 255.0f;
    out[1] = static_cast<float>((c >> 8) & 0xFF) / 255.0f;
    out[2] = static_cast<float>(c & 0xFF) / 255.0f;
    out[3] = 1;
}

u32 pack(const float c[4]) {
    auto b = [](float f) { return static_cast<u32>(std::clamp(std::lround(f * 255.0f), 0L, 255L)); };
    return b(c[0]) << 16 | b(c[1]) << 8 | b(c[2]);
}

// A colour of the 256 programs name, as red-green-blue: the first 16 the
// theme's (ansi16), else blit's own for a dark or a light background.
u32 indexed(u32 i, bool dark, const u32* ansi16) {
    if (i < 16) return ansi16 ? ansi16[i] : (dark ? kDark16 : kLight16)[i];
    if (i < 232) {
        i -= 16;
        auto level = [](u32 v) { return v ? 55 + v * 40 : 0; };
        return level(i / 36) << 16 | level(i / 6 % 6) << 8 | level(i % 6);
    }
    const u32 g = 8 + (i - 232) * 10;
    return g << 16 | g << 8 | g;
}

// The colours a line can be lit in (TermCell::mark): red, yellow, cyan, magenta, green, blue.
constexpr u32 kMarkInks[] = {1, 3, 6, 5, 2, 4};

// `part` of the way from a to b.
u32 blend(u32 a, u32 b, float part) {
    u32 out = 0;
    for (const u32 shift : {16u, 8u, 0u}) {
        const float x = static_cast<float>(a >> shift & 0xFF), y = static_cast<float>(b >> shift & 0xFF);
        out |= static_cast<u32>(x + (y - x) * part + 0.5f) << shift;
    }
    return out;
}

u32 distance(u32 a, u32 b) {
    const int dr = static_cast<int>(a >> 16 & 0xFF) - static_cast<int>(b >> 16 & 0xFF), dg = static_cast<int>(a >> 8 & 0xFF) - static_cast<int>(b >> 8 & 0xFF),
              db = static_cast<int>(a & 0xFF) - static_cast<int>(b & 0xFF);
    return static_cast<u32>(dr * dr * 2 + dg * dg * 4 + db * db * 3);
}

// Colours for one frame of a screen: the popup's palette takes 32 inks and
// 7 backgrounds; the colours on screen take the first places free, and any
// beyond those the nearest taken.
struct Colours {
    std::vector<u32> inks, backs;  // red-green-blue
    u32 most = kSelectionTone - 1;  // (backgrounds)
    u32 ink(u32 rgb) {
        for (u32 i = 0; i < inks.size(); ++i)
            if (inks[i] == rgb) return i;
        if (inks.size() < 32) {
            inks.push_back(rgb);
            return static_cast<u32>(inks.size() - 1);
        }
        u32 best = 0;
        for (u32 i = 1; i < inks.size(); ++i)
            if (distance(inks[i], rgb) < distance(inks[best], rgb)) best = i;
        return best;
    }
    u32 back(u32 rgb, u32 deflt) {  // 0: the default background; 1-6 a tone
        if (rgb == deflt) return 0;
        for (u32 i = 0; i < backs.size(); ++i)
            if (backs[i] == rgb) return i + 1;
        if (backs.size() < most) {
            backs.push_back(rgb);
            return static_cast<u32>(backs.size());
        }
        u32 best = 0;
        u32 best_d = distance(deflt, rgb);
        for (u32 i = 0; i < backs.size(); ++i)
            if (distance(backs[i], rgb) < best_d) best = i + 1, best_d = distance(backs[i], rgb);
        return best;
    }
};

// A terminal's pictures (sixel's, kitty's), over its box: on the GPU once
// each (and let go of when none on the screen or in the history has those
// pixels any more), and drawn where their lines are on show, each pixel a
// pixel unless it fills the cells it was given. (v.mu is held.)
void pictures(FrameDesc& fd, TermView& v, int x, int y, int w, int h, int cw, int ch, Renderer& gpu) {
    const Term& t = v.term;
    if (v.pics_device != gpu.device_generation()) {  // (the GPU's device made again: its pictures put on the new one)
        v.pics_device = gpu.device_generation();
        v.pics.clear();
        v.pics_gen = ~0ull;
    }
    if (v.pics_gen != t.pictures_generation()) {
        v.pics_gen = t.pictures_generation();
        std::erase_if(v.pics, [&](const auto& g) {
            const bool used = std::ranges::any_of(t.pictures(), [&](const TermPicture& p) { return p.rgba == g.first; });
            if (!used) gpu.image_drop(g.second);
            return !used;
        });
        for (const TermPicture& p : t.pictures())
            if (p.rgba && std::ranges::none_of(v.pics, [&](const auto& g) { return g.first == p.rgba; }))
                if (const u32 id = gpu.image_add(p.rgba->data(), static_cast<int>(p.w), static_cast<int>(p.h))) v.pics.emplace_back(p.rgba, id);
    }
    const bool alt = t.alt_screen();
    for (const TermPicture& p : t.pictures()) {
        if (p.alt != alt || fd.picture_count >= std::size(fd.pictures) || (!alt && p.line < t.lines_gone())) continue;
        const i64 row = alt ? static_cast<i64>(p.line) : v.index_row(p.line - t.lines_gone());
        if (row == TermView::kNoRow || row + static_cast<i64>(p.rows) <= 0 || row >= static_cast<i64>(v.rows)) continue;
        u32 image = 0;
        for (const auto& [pixels, id] : v.pics)
            if (pixels == p.rgba) image = id;
        if (!image) continue;
        PictureDraw& d = fd.pictures[fd.picture_count++];
        d = PictureDraw{};
        d.image = image;
        const float left = static_cast<float>(x + v.pad_x + static_cast<int>(p.col) * cw + static_cast<int>(p.off_x));
        const float top = static_cast<float>(y + v.pad_y + static_cast<int>(row) * ch + static_cast<int>(p.off_y));
        d.rect[0] = left, d.rect[1] = top;
        d.rect[2] = left + static_cast<float>(p.fit ? static_cast<int>(p.cols) * cw : static_cast<int>(p.w));
        d.rect[3] = top + static_cast<float>(p.fit ? static_cast<int>(p.rows) * ch : static_cast<int>(p.h));
        d.clip[0] = x, d.clip[1] = y, d.clip[2] = x + w, d.clip[3] = y + h;
        d.after = fd.popup_count;  // (over the terminal's box, under what is over that)
        d.clear = true;
    }
}

// Its shell's marks (v.mu held). Down the left margin, by each prompt in
// the view, a bar: the command's ink by how it ended (the theme's for
// added lines when it exited 0, for errors when not, muted while it runs or
// gave no code), the accent for the one gone to last. Down the right edge,
// when what is kept is more than the view, each command that ended, at its
// place in the whole (an error's over a success's). Each in a box of its
// own in the margin, whose one cell reaches past it: only the bar's side
// of the cell is drawn.
void marks(FrameDesc& fd, TermView& v, int x, int y, int w, int h, int cw, int /*ch*/, Font& font, const Theme& theme, Font* size) {
    const Term& t = v.term;
    const std::deque<TermCommand>& cmds = t.commands();
    const u64 hist = t.history(), top = v.top_place(), total = v.blocks.count();  // (of the rows shown)
    const bool ends = hist > 0 && !t.alt_screen();
    const u64 key = t.commands_generation() * 31 ^ (t.lines_gone() + top) * 7 ^ total * 0x9E3779B97F4A7C15ull ^ v.blocks.generation() * 0xC2B2AE3D27D4EB4Full ^ static_cast<u64>(v.rows) << 40 ^ font.generation() * 131 ^ static_cast<u64>(v.chosen + 1) * 977 ^ hist * 3;
    if (key != v.marks_drawn || v.prompts_box.rows != v.rows) {
        v.marks_drawn = key;
        auto ink_of = [&](const TermCommand& m, bool chosen) -> u32 { return chosen ? kInkAccent : !m.ended || m.exit < 0 ? kInkMuted : m.exit == 0 ? kInkAdded : kInkDiagnostic; };
        v.prompts_box.resize(1, v.rows);
        v.ends_box.resize(1, v.rows);
        std::ranges::fill(v.prompts_box.cells, 0u);
        std::ranges::fill(v.ends_box.cells, 0u);
        const u32 bar = font.glyph(0x258E) & (Font::kWide - 1), edge = font.glyph(0x2595) & (Font::kWide - 1);
        std::vector<u8> prio(v.rows, 0);
        for (size_t i = 0; i < cmds.size(); ++i) {
            const TermCommand& m = cmds[i];
            if (m.prompt < t.lines_gone()) continue;
            const u64 at = m.prompt - t.lines_gone();
            if (const i64 row = v.index_row(at); !t.alt_screen() && row >= 0 && row < static_cast<i64>(v.rows))
                v.prompts_box.cells[static_cast<size_t>(row)] = bar | ink_of(m, static_cast<i64>(i) == v.chosen) << kCellInkShift;
            if (ends && m.ended && m.exit >= 0) {
                const u32 r = static_cast<u32>(std::min<u64>(v.rows - 1, v.blocks.places(at) * v.rows / std::max<u64>(total, 1)));
                const u8 pr = m.exit == 0 ? 1 : 2;
                if (pr > prio[r]) prio[r] = pr, v.ends_box.cells[r] = edge | ink_of(m, false) << kCellInkShift;
            }
        }
    }
    auto put = [&](TextBox& box, int left, int width, int pad) {
        if (fd.popup_count >= std::size(fd.popups) || width <= 0) return;
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = left, q.y = y, q.w = width, q.h = h;
        q.pad_x = pad, q.pad_y = v.pad_y;
        q.cols = 1, q.rows = box.rows;
        q.cells = box.cells.data();
        q.border_px = 0;
        q.bg = theme.bg;
        q.font = size;  // (a zoomed split's rows)
    };
    if (v.pad_x > 0) put(v.prompts_box, x, std::max(1, v.pad_x - 1), 0);  // (the cell's left part: the bar is its left quarter)
    if (ends) {
        const int right = x + v.pad_x + static_cast<int>(v.cols) * cw;  // (where the grid ends: the margin is what is right of it)
        put(v.ends_box, right, x + w - right, x + w - right - cw);       // (the cell's right part: the bar is its right eighth)
    }
}

// What is said at the right of a command's prompt: what is folded of its
// output (a filter's, with its text), and how long it took.
struct BlockTag {
    u32 row = 0, col = 0;
    u64 id = 0;
    std::string fold, took;
    bool selected = false;  // (rows folded there are selected: they are copied too)
};

// (v.mu held.) Those in the view: on the first row of the prompt (of what
// was typed, when that is longer) with room for it after its text; a fold
// with no room is said over the end of the first in the view, and so is the
// time of the command gone to.
std::vector<BlockTag> block_tags(TermView& v, u32 rows, u32 cols, bool times) {
    std::vector<BlockTag> out;
    const Term& t = v.term;
    const std::deque<TermCommand>& cmds = t.commands();
    for (size_t i = 0; i < cmds.size(); ++i) {
        const TermCommand& c = cmds[i];
        u64 a = 0, b = 0;
        if (!term_head_rows(t, i, &a, &b)) continue;
        if (v.index_row(a) >= static_cast<i64>(rows)) break;  // (they go down the view)
        if (v.index_row(b - 1) < 0) continue;
        BlockTag g;
        g.id = c.id;
        if (const TermBlocks::Fold* f = v.blocks.find(c.id)) {
            const std::string of = term_count_text(f->lines) + (f->lines == 1 ? " line" : " lines");
            g.fold = f->filter ? "\xE2\x96\xB8 " + term_count_text(f->kept) + " of " + of + " with " + text_cut(f->filter->typed(), 24) : "\xE2\x96\xB8 " + of;
            u64 x = 0, y = 0;
            g.selected = v.selected && term_output_rows(t, i, &x, &y) && v.sel_line0 < y && v.sel_line1 >= x;
        }
        if (times && c.ended && c.took_ns()) g.took = (g.fold.empty() ? "" : "  ") + term_took_text(c.took_ns());
        const u32 wide = static_cast<u32>(text_chars(g.fold) + text_chars(g.took));
        if (!wide || wide + 2 > cols) continue;
        g.col = cols - wide;
        i64 at = -1, first = -1;
        for (u64 k = a; k < b && at < 0; ++k) {
            const i64 row = v.index_row(k);
            if (row < 0 || row >= static_cast<i64>(rows)) continue;
            if (first < 0) first = row;
            if (vi_len(t, k) + 2 <= g.col) at = row;
        }
        if (at < 0 && (!g.fold.empty() || static_cast<i64>(i) == v.chosen)) at = first;
        if (at < 0) continue;
        g.row = static_cast<u32>(at);
        out.push_back(std::move(g));
    }
    return out;
}

}  // namespace

// (v.mu held.) terminal.fold_over: each command that has ended since this
// was last asked, that did well, and whose output is longer, folded.
void TermTabs::folds_ended(TermView& v) {
    const Term& t = v.term;
    const std::deque<TermCommand>& cmds = t.commands();
    const u64 over = host_.fold_over();
    v.hold();
    const u64 top = v.scroll ? v.held.top : ~0ull;  // (scrolled back: the view stays on its lines, whatever is folded under it)
    for (size_t i = 0; i < cmds.size(); ++i) {
        const TermCommand& c = cmds[i];
        if (c.id <= v.folds_seen) continue;
        if (!c.ended && c.output != ~0ull) break;  // (it runs)
        if (!c.ended) continue;
        v.folds_seen = c.id;
        u64 a = 0, b = 0;
        std::string why;
        if (c.exit <= 0 && term_output_rows(t, i, &a, &b) && b - a > over) block_fold_one(v, i, 1, &why);
    }
    if (top != ~0ull) v.top_at(top - v.first_line()), v.placed();
}

// (v.mu held.) A search's matches in the rows of the view: asked for each
// run of rows that follow on (a fold's rows are in between).
void TermTabs::lit_rows(TermView& v, u32 rows, u32 cols, std::vector<TermLit>* out) {
    const Term& t = v.term;
    const u64 gone = t.alt_screen() ? 0 : t.lines_gone();
    for (u32 r = 0; r < rows;) {
        const u64 index = v.row_index(r);
        if (index == ~0ull) break;
        u32 e = r + 1;
        while (e < rows && v.row_index(e) == index + (e - r)) ++e;
        std::vector<TermLit> some;
        host_.find_lit(v.doc, gone + index, e - r, cols, t.alt_screen(), &some);
        for (TermLit& m : some) m.row += r, out->push_back(m);
        r = e;
    }
}

// Draws each terminal tab on show in its pane, over the text area: one box
// of the screen's cells, with the screen's colours.
void TermTabs::layout(std::span<const Placed> on_show, FrameDesc& fd) {
    const TabLooks tl = host_.looks();
    Font& font = *tl.font;
    const Theme& theme = *tl.theme;
    held_until_ns_ = guesses_until_ns_ = 0;
    std::vector<std::pair<TermView*, bool>> focus_news;  // (told after: not under its lock)
    for (const Placed& at : on_show) {
        if (fd.popup_count >= std::size(fd.popups)) continue;
        TermView& v = *at.view;
        // (A split zoomed to a size of its own: its cells that size; they
        // are made in the window's font all the same, the renderer puts them
        // in the split's.)
        const Font& size = at.font ? *at.font : font;
        const int cw = size.cell_w(), ch = size.cell_h();
        v.cw = cw, v.ch = ch;
        const int x = at.x, y = at.y, w = at.w, h = at.h;
        u32 cols, rows;
        if (!grid(w, h, cw, ch, &cols, &rows)) continue;
        const int margin = cw / 2;
        v.x = x, v.y = y, v.area_w = w, v.area_h = h, v.pad_x = margin, v.pad_y = (h - static_cast<int>(rows) * ch) / 2;
        const bool focused = at.focused;
        std::lock_guard lock(v.mu);
        Term& t = v.term;
        const bool px = t.cell_w() != static_cast<u32>(cw) || t.cell_h() != static_cast<u32>(ch);  // (a new font size: the size in pixels is new)
        t.set_cell_px(static_cast<u32>(cw), static_cast<u32>(ch));
        // A new width wraps the whole history again, under the lock the
        // program's output waits on: while the size keeps changing (a split
        // or the window being dragged) that waits until it has settled, and
        // the screen is drawn at its old size meanwhile.
        constexpr u64 kSettleNs = 120'000'000ull;
        if (const u64 wanted = static_cast<u64>(cols) << 32 | rows; wanted != v.size_wanted) v.size_wanted = wanted, v.size_since = now_ns();
        if (t.cols() != cols && !px && t.history() > 0 && now_ns() - v.size_since < kSettleNs) {
            held_until_ns_ = held_until_ns_ ? std::min(held_until_ns_, v.size_since + kSettleNs) : v.size_since + kSettleNs;
            cols = t.cols(), rows = t.rows();
        }
        if (v.joining) cols = t.cols(), rows = t.rows();  // (what it wrote before is still coming, at the size it had then)
        if (t.cols() != cols || t.rows() != rows || px) {  // the tab's size: the program is told (in pixels too, for its pictures)
            if (t.cols() != cols) v.selected = v.selecting = false;  // (its lines are wrapped again: the places chosen are not where they were)
            if (t.cols() != cols || t.rows() != rows) t.resize(cols, rows);
            if (v.conn) v.conn->resize(v.proc.id, rows, cols, cols * static_cast<u32>(cw), rows * static_cast<u32>(ch));
            else if (!v.joining) v.size_told();
        }
        v.hold();
        if (host_.fold_over() > 0) folds_ended(v);
        v.scroll = std::min<u64>(v.scroll, v.deep());
        if (v.vi.on) v.top_at(vi_index(t, v.vi.top));  // (copy mode's view stays on its lines as the program writes)
        v.placed();
        // Focus events (1004): the program told as the keyboard comes and goes.
        if (t.focus_events() && focused != v.focus_told) focus_news.emplace_back(&v, focused);
        v.focus_told = focused;
        // The colours it is drawn with, for a program that asks (OSC 10, 11,
        // 12 and 4: a light or a dark theme), told again as the theme changes.
        if (const u64 looks = tl.theme_gen * 0x9E3779B97F4A7C15ull ^ static_cast<u64>(pack(theme.fg)) << 24 ^ pack(theme.bg) ^ static_cast<u64>(pack(theme.cursor)) << 40 ^ 1;
            looks != v.colours_told) {
            v.colours_told = looks;
            const bool dark = is_dark(theme.bg);
            u32 ansi16[16];
            const bool has16 = tl.colours && tl.colours->ansi.size() == 16;
            for (u32 i = 0; has16 && i < 16; ++i) {
                const Rgb& c = tl.colours->ansi[i];
                const float f[4] = {c.r, c.g, c.b, 1};
                ansi16[i] = pack(f);
            }
            u32 all[256];
            for (u32 i = 0; i < 256; ++i) all[i] = indexed(i, dark, has16 ? ansi16 : nullptr);
            t.set_colours(pack(theme.fg), pack(theme.bg), pack(theme.cursor), all);
        }
        // Synchronized output (2026): a screen mid-change is not drawn (what
        // was drawn before stays), for no more than 150 ms; a frame then.
        constexpr u64 kHeldMostNs = 150'000'000ull;
        if (const u64 since = t.synchronized_since(); since && v.cols == cols && v.rows == rows && v.drawn && now_ns() - since < kHeldMostNs) {
            held_until_ns_ = held_until_ns_ ? std::min(held_until_ns_, since + kHeldMostNs) : since + kHeldMostNs;
        } else {
            const u64 lit = host_.find_key(v.doc);  // (a search's matches)
            // Predictive echo: guesses not echoed in time (a password's prompt)
            // go, and none are made until Return; those left shown once echoes
            // are slow (terminal.predict "auto": 30 ms), or always ("on").
            const u64 no_echo_ns = std::max<u64>(1'500'000'000ull, 3 * v.echo_ns);
            if (!v.guesses.empty() && now_ns() - v.guesses.front().at > no_echo_ns) v.guess_stop(true);
            if (!v.guesses.empty()) {  // (a frame when they will have gone: the echo slower than the first frame due allowed for)
                const u64 gone = v.guesses.front().at + no_echo_ns + 1'000'000ull;
                guesses_until_ns_ = guesses_until_ns_ ? std::min(guesses_until_ns_, gone) : gone;
            }
            const int predict = v.conn ? host_.predict() : 0;
            const bool guesses = !v.guesses.empty() && v.scroll == 0 && !t.alt_screen() && (predict == 2 || (predict == 1 && v.echo_ns >= 30'000'000ull));
            v.guess_shown = guesses;
            u64 key = (guesses ? (v.guess_gen + 1) * 0xD6E8FEB86659FD93ull : 0) ^ lit * 0x9E3779B97F4A7C15ull ^ t.generation() * 1000003ull ^ v.scroll * 7919 ^ font.generation() * 31 ^ (focused ? 1 : 0) ^ static_cast<u64>(cols) << 40 ^
                      (v.selected ? v.sel_line0 * 131 + v.sel_line1 * 137 + v.sel_col0 * 139 + v.sel_col1 * 149 + 1 : 0) ^ static_cast<u64>(pack(theme.fg)) << 8 ^
                      static_cast<u64>(pack(theme.bg)) << 20 ^ tl.theme_gen * kFnvPrime ^ (v.vi.on ? (v.vi.gen + 1) * 0xC2B2AE3D27D4EB4Full : 0) ^ (v.broadcast ? 0x5bd1e995ull : 0) ^ (tl.redact ? 0x27D4EB2Full : 0) ^
                      (t.commands().empty() ? 0 : (v.blocks.generation() * 0xFF51AFD7ED558CCDull ^ t.commands_generation() * 0x9FB21C651E98DF25ull ^ static_cast<u64>(v.chosen + 2) * 0x2545F491ull ^ (host_.command_times() ? 0x1F35ull : 0)));
            if (key != v.drawn || v.cols != cols || v.rows != rows) {
                v.drawn = key;
                v.cols = cols, v.rows = rows;
                v.box.resize(cols, rows);
                const bool dark = is_dark(theme.bg);
                const u32 fg0 = pack(theme.fg), bg0 = pack(theme.bg);
                u32 ansi16[16];
                const u32* ansi = nullptr;  // (the theme's 16, if it has them)
                if (tl.colours && tl.colours->ansi.size() == 16) {
                    for (u32 i = 0; i < 16; ++i) {
                        const Rgb& c = tl.colours->ansi[i];
                        const float f[4] = {c.r, c.g, c.b, 1};
                        ansi16[i] = pack(f);
                    }
                    ansi = ansi16;
                }
                Colours pal;
                pal.inks.push_back(fg0);  // ([0] the default text colour)
                if (lit) pal.most = kMatchTone - 1;
                const u64 hist = t.history();
                std::vector<u64> at_row(rows);  // the row of what is kept, counted from the oldest, on each row of the view (~0: none)
                for (u32 r = 0; r < rows; ++r) at_row[r] = v.row_index(r);
                for (u32 r = 0; r < rows; ++r) {
                    const u64 line = at_row[r];
                    if (line == ~0ull) {  // (folded so far that what is left does not fill the view)
                        std::fill_n(v.box.cells.data() + static_cast<size_t>(r) * cols, cols, font.glyph(' ') & (Font::kWide - 1));
                        continue;
                    }
                    const TermCell* cells = line < hist ? t.history_line(line).data() : &t.at(static_cast<u32>(line - hist), 0);
                    const u32 n = line < hist ? static_cast<u32>(std::min<size_t>(t.history_line(line).size(), cols)) : cols;
                    u32* out = v.box.cells.data() + static_cast<size_t>(r) * cols;
                    for (u32 c = 0; c < n; ++c) {
                        const TermCell& tc = cells[c];
                        if (tc.attr & TermCell::kWideTail) continue;  // (drawn with its left half)
                        u32 fg = tc.fg == kTermDefault ? fg0 : (tc.fg >> 24) == 1 ? indexed(tc.fg & 0xFF, dark, ansi) : tc.fg & 0xFFFFFF;
                        u32 bg = tc.bg == kTermDefault ? bg0 : (tc.bg >> 24) == 1 ? indexed(tc.bg & 0xFF, dark, ansi) : tc.bg & 0xFFFFFF;
                        if (tc.attr & TermCell::kInverse) std::swap(fg, bg);
                        if (const u32 mark = tc.mark()) bg = blend(bg, indexed(kMarkInks[mark - 1], dark, ansi), 0.3f);  // (a line that matched: StreamTab::watch)
                        if (tc.attr & TermCell::kDim) {  // (halfway to the background)
                            fg = ((fg >> 16 & 0xFF) + (bg >> 16 & 0xFF)) / 2 << 16 | ((fg >> 8 & 0xFF) + (bg >> 8 & 0xFF)) / 2 << 8 | ((fg & 0xFF) + (bg & 0xFF)) / 2;
                        }
                        u32 style = (tc.attr & TermCell::kBold ? Font::kBold : 0) | (tc.attr & TermCell::kItalic ? Font::kItalic : 0) |
                                    (tc.attr & TermCell::kUnderline ? Font::kUnderline : 0) | (tc.attr & TermCell::kStrike ? Font::kStrike : 0);
                        const u32 cp = (tc.attr & TermCell::kHidden) || (tc.cp & kTermCpMask) < 0x20 ? ' ' : tc.cp & kTermCpMask;
                        u32 g = font.glyph(cp, style && font.ensure_style(style) ? style : 0);
                        u32 slot = g & (Font::kWide - 1);
                        u32 slot2 = slot + 1;  // (a wide one's right half)
                        if ((tc.cp >> kTermClusterShift) && cp != ' ') {
                            // A cluster: an emoji sequence (a skin tone, VS16) as the
                            // colour font's one picture of it, where it has one;
                            // else each mark drawn over the character, as the
                            // editor draws them (textbox.hpp).
                            const std::u32string all = term_cluster(tc.cp);
                            const bool wide = (g & Font::kWide) || (tc.attr & TermCell::kWide);
                            u32 whole = 0;
                            if (wide && all.size() <= 12) {
                                u32 seq[12];
                                for (size_t k = 0; k < all.size(); ++k) seq[k] = static_cast<u32>(all[k]);
                                whole = font.sequence_glyph(seq, all.size());
                            }
                            if (whole) {
                                slot = whole, slot2 = whole + 1;
                                g |= Font::kWide;
                            } else {
                                u32 right = (g & Font::kWide) ? slot + 1 : font.glyph(' ') & (Font::kWide - 1);
                                for (size_t k = 1; k < all.size(); ++k) {
                                    const u32 m = static_cast<u32>(all[k]);
                                    if (m == 0x200D || m - 0xFE00 < 16 || m - 0x1F3FB < 5 || m == 0x200B || m == 0x200C) continue;  // (joiners, selectors, skin tones: nothing drawn)
                                    if (!wide) {
                                        slot = font.mark(slot, m) & (Font::kWide - 1);
                                    } else {
                                        slot = font.mark(slot, m, 1) & (Font::kWide - 1);
                                        right = font.mark(right, m, 2) & (Font::kWide - 1);
                                    }
                                }
                                slot2 = right;
                                if (wide) g |= Font::kWide;
                            }
                        }
                        u32 cell = slot | pal.ink(fg) << kCellInkShift;
                        if (const u32 tone = pal.back(bg, bg0)) cell |= kCellSelected | tone << kCellDecoShift;
                        // Selected: its own tone.
                        auto in_selection = [&](u32 col) {
                            if (!v.selected) return false;
                            const bool after_start = line > v.sel_line0 || (line == v.sel_line0 && col >= v.sel_col0);
                            const bool before_end = line < v.sel_line1 || (line == v.sel_line1 && col < v.sel_col1);
                            return after_start && before_end;
                        };
                        if (in_selection(c)) cell = (cell & ~(kCellDecoMask)) | kCellSelected | kSelectionTone << kCellDecoShift;
                        out[c] = cell;
                        if ((g & Font::kWide) || (tc.attr & TermCell::kWide)) {
                            if (c + 1 < cols) out[c + 1] = (cell & ~0xFFFFu) | ((g & Font::kWide) ? slot2 : font.glyph(' ') & (Font::kWide - 1));
                        }
                    }
                    // The rest of a line from the history that is shorter than the view.
                    for (u32 c = n; c < cols; ++c) out[c] = font.glyph(' ') & (Font::kWide - 1);
                }
                // Secrets in what the program wrote drawn masked, a dot a
                // cell (only what is drawn: copying gives the text). Each
                // row read as one byte a cell, those not ASCII a byte no
                // token has, so that bytes and columns are one.
                if (tl.redact) {
                    const u32 dot = font.glyph(0x2022) & (Font::kWide - 1);
                    std::string text;
                    for (u32 r = 0; r < rows; ++r) {
                        const u64 line = at_row[r];
                        if (line == ~0ull) continue;
                        const TermCell* cells = line < hist ? t.history_line(line).data() : &t.at(static_cast<u32>(line - hist), 0);
                        const u32 n = line < hist ? static_cast<u32>(std::min<size_t>(t.history_line(line).size(), cols)) : cols;
                        text.assign(n, '\x01');
                        for (u32 c = 0; c < n; ++c)
                            if (const u32 cp = cells[c].cp & kTermCpMask; cp >= 0x20 && cp < 0x7F && !(cells[c].attr & TermCell::kWideTail)) text[c] = static_cast<char>(cp);
                        u32* out = v.box.cells.data() + static_cast<size_t>(r) * cols;
                        for (const SecretSpan& sp : redact_line(text, RedactKind::kText))
                            for (u32 c = sp.begin; c < sp.end && c < cols; ++c) out[c] = (out[c] & ~0xFFFFu) | dot;
                    }
                }
                // The guesses, underlined, where their echo will be.
                if (guesses)
                    for (const TermView::Guess& g : v.guesses) {
                        const i64 row = v.index_row(hist + g.row);
                        if (row < 0 || row >= static_cast<i64>(rows) || g.col >= cols) continue;
                        const u32 style = font.ensure_style(Font::kUnderline) ? Font::kUnderline : 0;
                        v.box.cells[static_cast<size_t>(row) * cols + g.col] = (font.glyph(g.cp, style) & (Font::kWide - 1)) | pal.ink(fg0) << kCellInkShift;
                    }
                // A search's matches, the one chosen as what is selected.
                if (lit) {
                    std::vector<TermLit> found;
                    lit_rows(v, rows, cols, &found);
                    for (const TermLit& m : found)
                        for (u32 c = m.col0; c < m.col1 && c < cols; ++c) {
                            u32& cell = v.box.cells[static_cast<size_t>(m.row) * cols + c];
                            cell = (cell & ~kCellDecoMask) | kCellSelected | (m.chosen ? kSelectionTone : kMatchTone) << kCellDecoShift;
                        }
                }
                // The cursor: a block where it is, the character on it in the background's colour.
                // Or the shape the program asked for (DECSCUSR: 3 and 4 an
                // underline, 5 and 6 a bar, Vim's Insert mode's), in the text's colour.
                if (const i64 row = v.index_row(hist + t.cursor_row()); v.scroll == 0 && row >= 0 && row < static_cast<i64>(rows) && t.cursor_visible() && !v.ended && !v.vi.on) {
                    u32& cell = v.box.cells[static_cast<size_t>(row) * cols + t.cursor_col()];
                    const u32 shape = t.cursor_shape();
                    if (focused && shape >= 3) cell = (cell & ~0xFFFFu) | (font.mark(cell & 0xFFFFu, shape >= 5 ? Font::kMarkBar : Font::kMarkUnderline) & (Font::kWide - 1));
                    else if (focused) cell = (cell & 0xFFFFu) | pal.ink(bg0) << kCellInkShift | kCellSelected;
                    else cell = (cell & ~(kCellDecoMask | kCellSelected)) | kCellSelected | kSelectionTone << kCellDecoShift;  // (an outline would be better: dim)
                }
                // Words of blit's own over a row, from a column: in the selection's tone.
                auto label = [&](u32 row, u32 col, std::string_view text) {
                    u32* out = v.box.cells.data() + static_cast<size_t>(row) * cols;
                    for (size_t k = 0; k < text.size() && col < cols;) {
                        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(text.data()) + k, text.size() - k);
                        k += d.len;
                        const u32 cp = d.cp;
                        out[col++] = (font.glyph(cp) & (Font::kWide - 1)) | pal.ink(fg0) << kCellInkShift | kCellSelected | kSelectionTone << kCellDecoShift;
                    }
                };
                // At the right of each command's prompt: how long it took, and what is folded of what it printed.
                v.tags.clear();
                if (!t.commands().empty() && !t.alt_screen()) {
                    const u32 quiet = ((fg0 >> 16 & 0xFF) + (bg0 >> 16 & 0xFF)) / 2 << 16 | ((fg0 >> 8 & 0xFF) + (bg0 >> 8 & 0xFF)) / 2 << 8 | ((fg0 & 0xFF) + (bg0 & 0xFF)) / 2;
                    const u32 plain = pal.ink(quiet), strong = pal.ink(fg0);
                    for (const BlockTag& g : block_tags(v, rows, cols, host_.command_times())) {
                        u32* out = v.box.cells.data() + static_cast<size_t>(g.row) * cols;
                        u32 col = g.col;
                        for (u32 c = col - 2; c < col; ++c) out[c] = font.glyph(' ') & (Font::kWide - 1);  // (a long command line stops short of it)
                        for (const auto& [text, bright] : {std::pair<const std::string&, bool>{g.fold, true}, {g.took, false}})
                            for (size_t k = 0; k < text.size() && col < cols;) {
                                const Decoded d = decode_utf8(reinterpret_cast<const u8*>(text.data()) + k, text.size() - k);
                                k += d.len;
                                out[col++] = (font.glyph(d.cp) & (Font::kWide - 1)) | (bright ? strong : plain) << kCellInkShift | (g.selected ? kCellSelected | kSelectionTone << kCellDecoShift : 0);
                            }
                        v.tags.push_back({g.row, g.col, col, g.id});
                    }
                }
                // Copy mode: its cursor, a block, and its status over the view's last row.
                if (v.vi.on) {
                    if (const i64 row = v.index_row(vi_index(t, v.vi.line)); row >= 0 && row < static_cast<i64>(rows)) {
                        u32& cell = v.box.cells[static_cast<size_t>(row) * cols + std::min(v.vi.col, cols - 1)];
                        cell = (cell & 0xFFFFu) | pal.ink(bg0) << kCellInkShift | kCellSelected;
                    }
                    std::string right;
                    const std::string left = " " + vi_status(v, &right);
                    right += " ";
                    u32* out = v.box.cells.data() + static_cast<size_t>(rows - 1) * cols;
                    for (u32 c = 0; c < cols; ++c) out[c] = (font.glyph(' ') & (Font::kWide - 1)) | kCellSelected | kSelectionTone << kCellDecoShift;
                    label(rows - 1, 0, left);
                    if (right.size() + left.size() < cols) label(rows - 1, cols - static_cast<u32>(right.size()), right);
                }
                // Typing broadcast to it: said at its top right.
                if (v.broadcast && cols > 12) label(0, cols - 11, " BROADCAST ");
                for (u32 i = 0; i < 32; ++i) rgb_of(i < pal.inks.size() ? pal.inks[i] : fg0, v.palette[i]);
                for (u32 i = 1; i < kSelectionTone; ++i) rgb_of(i - 1 < pal.backs.size() ? pal.backs[i - 1] : bg0, v.tones[i]);
                std::memcpy(v.tones[kSelectionTone], theme.sel, sizeof v.tones[kSelectionTone]);
                if (lit)  // (as a match in the text is lit: the background a way toward the theme's tint)
                    for (int k = 0; k < 3; ++k) v.tones[kMatchTone][k] = theme.bg[k] + (theme.tint[k] - theme.bg[k]) * 0.4f;
            }
        }
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = x, q.y = y, q.w = w, q.h = h;
        q.pad_x = v.pad_x, q.pad_y = v.pad_y;
        q.cols = v.box.cols, q.rows = v.box.rows;
        q.cells = v.box.cells.data();
        q.border_px = 0;
        q.bg = theme.bg;
        q.sel = theme.cursor;
        q.tones = &v.tones[0][0];
        q.palette = &v.palette[0][0];
        q.font = at.font;
        if (!t.pictures().empty() || !v.pics.empty()) pictures(fd, v, x, y, w, h, cw, ch, gpu_);
        if (!t.commands().empty()) marks(fd, v, x, y, w, h, cw, ch, font, theme, at.font);
    }
    for (const auto& [v, in] : focus_news) v->send(in ? "\x1b[I" : "\x1b[O");
}

// ---------------------------------------------------------------- keys, text, the mouse

// What is selected, as text ("": nothing, or its lines have gone from the history).
std::string TermTabs::selected_text(TermView& v) {
    if (!v.selected) return {};
    std::lock_guard lock(v.mu);
    v.hold();
    return v.selected ? term_part_text(v.term, v.sel_line0, v.sel_col0, v.sel_line1, v.sel_col1) : std::string();
}

void TermTabs::copy(TermView& v) {
    if (const std::string text = selected_text(v); v.selected) host_.clipboard_set(text);
}

void TermTabs::paste(TermView& v, const std::string& text) {
    if (text.empty()) return;
    vi_leave(v);
    // Several lines into a shell that runs each as it comes (no bracketed
    // paste asked for): asked about first.
    bool bracketed;
    {
        std::lock_guard lock(v.mu);
        bracketed = v.term.bracketed_paste();
    }
    std::string_view body = text;
    while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) body.remove_suffix(1);
    if (!bracketed && !v.stream() && !v.follow && body.find_first_of("\r\n") != std::string_view::npos && host_.paste_ask(v, text)) return;
    paste_text(v, text);
}

void TermTabs::paste_text(TermView& v, const std::string& given, bool run) {
    // (No escape or control characters: a clipboard holding ESC [ 2 0 1 ~
    // would end a bracketed paste and run what follows it as typed.)
    const std::string text = Term::paste_safe(given);
    if (text.empty() && !run) return;
    vi_leave(v);
    std::string out;
    if (v.stream()) {  // (a line's end as Return sends it to the port: CR, LF or both)
        out = stream_lines(text, v.stream()->return_bytes());
    } else {
        for (size_t i = 0; i < text.size(); ++i) {  // (a terminal sends Return: one for a line's end, CRLF too)
            if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
            out += text[i] == '\n' ? '\r' : text[i];
        }
    }
    bool bracketed;
    {
        std::lock_guard lock(v.mu);
        bracketed = v.term.bracketed_paste();
    }
    if (bracketed && !out.empty()) out = "\x1b[200~" + out + "\x1b[201~";
    if (run) out += v.stream() ? v.stream()->return_bytes() : "\r";
    v.scroll = 0;
    v.selected = false;
    type(v, out);
}

void TermTabs::type(TermView& v, std::string_view bytes) {
    v.send(bytes);
    if (v.broadcast) host_.broadcast(v, bytes);
}

// A key to one terminal, as its program asked for keys: whether it was told of it.
bool TermTabs::send_key(TermView& v, const TermKey& k) {
    KeyModes m;
    {
        std::lock_guard lock(v.mu);
        m.flags = v.term.kitty_keys(), m.other_keys = v.term.modify_other_keys();
        // (A shell that marks nothing, back at its prompt, and the program
        // that had asked gone without taking it back: it crashed.)
        if ((m.flags || m.other_keys) && v.tty() >= 0 && v.keys_owner > 0 && v.keys_owner != v.pid() && ::tcgetpgrp(v.tty()) == v.pid() &&
            ::kill(-v.keys_owner, 0) != 0 && errno == ESRCH) {
            v.term.forget_keys();
            m.flags = m.other_keys = 0;
        }
        m.app_cursor = v.term.app_cursor_keys();
    }
    m.alt_escapes = kCtrlShared;
    const std::string enter = v.stream() ? v.stream()->return_bytes() : "\r";  // (a serial tab's: CR, LF or both, as chosen)
    m.enter = enter.c_str();
    if (k.event == TermKey::kRelease && !std::erase(v.keys_held, k.id)) return false;
    if (m.flags & kKeysSerials) m.serial = v.key_serial = v.key_serial % 0x7FFFFFFF + 1;
    const std::string s = key_report(k, m);
    if (s.empty()) return false;
    if (k.event == TermKey::kPress && key_release_due(k, m) && !std::ranges::contains(v.keys_held, k.id)) v.keys_held.push_back(k.id);
    v.send(s);
    return true;
}

bool TermTabs::type_key(TermView& v, const TermKey& k) {
    const bool told = send_key(v, k);
    if (v.broadcast) host_.broadcast_key(v, k);
    return told;
}

void TermTabs::key_up(TermView& v, const SDL_KeyboardEvent& k) {
    const TermKey key = term_key(k);
    if (v.key_typed && v.key_typed->id == key.id) v.key_typed.reset();  // (it typed nothing: an accent waiting for its letter)
    send_key(v, key);
}

bool TermTabs::spare_key(TermView& v, const SDL_KeyboardEvent& k) {
    if (v.follow || v.vi.on || v.stream()) return false;
    {
        std::lock_guard lock(v.mu);
        if (!(v.term.kitty_keys() & (kKeysApart | kKeysAll))) return false;
    }
    v.scroll = 0;
    v.selected = false;
    return type_key(v, term_key(k));
}

void TermTabs::set_broadcast(TermView& v, bool on) {
    v.broadcast = on;
    v.drawn = ~0ull;
}

bool TermTabs::broadcasting(const TermView& v) { return v.broadcast; }

TermTabs::Key TermTabs::key(TermView& v, const SDL_KeyboardEvent& k, bool command) {
    const bool cmd = k.mod & kPrimaryMod, ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    v.alt_text = false;  // (a key's text, Meta's: only the text that comes with this key)
    v.key_typed.reset();
    if ((v.keep || v.stream()) && k.key == SDLK_F8 && !ctrl && !alt && !(k.mod & SDL_KMOD_GUI)) return Key::kNotMine;  // (a build's output, a board's: F8 is the editor's, their problems)
    // The editor's own shortcuts stay its (Cmd+W, Cmd+T, Cmd+1 ...), but for
    // copying, pasting, choosing all and clearing. Where Ctrl is the editor's
    // key those are Ctrl+Shift's, as in other terminals, and Ctrl alone is
    // the program's (Ctrl+F4 still closes the tab).
    if (kCtrlShared && ctrl && !shift && !alt && k.key == SDLK_F4) return Key::kNotMine;
    if (kCtrlShared && editors_in_terminal(k.key, ctrl, alt, shift)) return Key::kNotMine;  // (the splits, the debug console)
    // (A command chosen in Command search comes as its key, by the editor's
    // own modifier: copying and the rest are the terminal's to do, and no
    // key of a command is the program's: "Close the tab" is not Ctrl+W to
    // the shell, nor "Copy" Ctrl+C to the program.)
    if (command ? cmd : kCtrlShared ? ctrl && shift : cmd) {
        if (k.key == SDLK_C) return copy(v), Key::kTook;
        if (k.key == SDLK_V) return paste(v, host_.clipboard_get()), Key::kTook;
        if (k.key == SDLK_A && shift && !kCtrlShared) {
            std::string why;
            select_output(v, &why);
            return Key::kChanged;
        }
        if (k.key == SDLK_A) {  // everything, the history too (then Cmd+C)
            std::lock_guard lock(v.mu);
            v.hold();
            v.selected = true;
            v.sel_line0 = 0, v.sel_col0 = 0;
            v.sel_line1 = v.term.history() + v.term.rows() - 1, v.sel_col1 = v.term.cols();
            return Key::kChanged;
        }
        if (k.key == SDLK_K && v.stream()) {  // a serial tab's (an RTT channel's): what came goes (the device is not sent Ctrl+L)
            v.stream()->clear();
            v.scroll = 0;
            v.selected = false;
            return Key::kChanged;
        }
        // Its shell's commands (OSC 133): the prompt before or after the
        // one at the view's top, and (Cmd+Shift+A, a Mac's) what the one
        // gone to printed, selected.
        if ((k.key == SDLK_UP || k.key == SDLK_DOWN) && !alt && !(ctrl && !kCtrlShared)) {  // (Cmd+Ctrl+Up, Down: the split's size, the editor's)
            std::string why;
            prompt_step(v, k.key == SDLK_UP ? -1 : 1, &why);
            return Key::kChanged;
        }
        if (k.key == SDLK_K && v.follow) {  // a follow-file tab's: what came goes (tail is not sent Ctrl+L)
            {
                std::lock_guard lock(v.mu);
                v.term.clear_history();
                v.term.feed("\x1b[2J\x1b[H");
            }
            v.scroll = 0;
            v.selected = false;
            return Key::kChanged;
        }
        if (k.key == SDLK_K) {  // the history goes, and the shell draws its prompt again
            {
                std::lock_guard lock(v.mu);
                v.term.clear_history();
            }
            v.scroll = 0;
            v.send("\x0c");
            return Key::kChanged;
        }
        if (!kCtrlShared || command || (k.key != SDLK_PAGEUP && k.key != SDLK_PAGEDOWN)) return Key::kNotMine;  // (Shift+Page Up there is still the history)
    }
    if (command) return Key::kNotMine;
    if (v.vi.on) return vi_key(v, k);
    // Ctrl+\ Ctrl+N: copy mode, as Neovim's terminal has it. Ctrl+\ waits
    // for the next key: Ctrl+\ again sends one, anything else sends it and then that key.
    const TermKey tk = term_key(k);
    if (key_is_modifier(tk.code)) {  // (told only to a program that asked for every key)
        if (!v.follow) type_key(v, tk);
        return Key::kTook;
    }
    if (const std::optional<TermKey> first = std::exchange(v.ctrl_backslash, std::nullopt)) {
        if (ctrl && !alt && k.key == SDLK_N) {
            vi_enter(v);
            return Key::kChanged;
        }
        if (!v.follow) {
            TermKey up = *first;
            up.event = TermKey::kRelease;
            type_key(v, *first);
            type_key(v, up);
        }
        if (ctrl && !alt && k.key == SDLK_BACKSLASH) return Key::kTookKey;
    } else if (ctrl && !alt && !shift && k.key == SDLK_BACKSLASH && !(k.mod & SDL_KMOD_GUI)) {
        v.ctrl_backslash = tk;
        return Key::kTookKey;
    }
    if (v.follow) {  // a follow-file tab is for reading: the history's keys, and nothing for tail
        const bool page = k.key == SDLK_PAGEUP || k.key == SDLK_PAGEDOWN;
        if (page || k.key == SDLK_HOME || k.key == SDLK_END) {
            std::lock_guard lock(v.mu);
            v.hold();
            const u64 rows = std::max<u32>(1, v.term.rows() - 1), hist = v.deep();
            v.scroll = k.key == SDLK_HOME ? hist : k.key == SDLK_END ? 0 : k.key == SDLK_PAGEUP ? std::min<u64>(v.scroll + rows, hist) : v.scroll > rows ? v.scroll - rows : 0;
            v.placed();
            return Key::kChanged;
        }
        if (k.key == SDLK_UP || k.key == SDLK_DOWN) {
            std::lock_guard lock(v.mu);
            v.hold();
            v.scroll = k.key == SDLK_UP ? std::min<u64>(v.scroll + 1, v.deep()) : v.scroll > 0 ? v.scroll - 1 : 0;
            v.placed();
            return Key::kChanged;
        }
        return ctrl && k.key == SDLK_TAB ? Key::kNotMine : Key::kTookKey;
    }
    if (shift && (k.key == SDLK_PAGEUP || k.key == SDLK_PAGEDOWN)) {  // the history
        std::lock_guard lock(v.mu);
        v.hold();
        const u64 page = std::max<u32>(1, v.term.rows() - 1);
        v.scroll = k.key == SDLK_PAGEUP ? std::min<u64>(v.scroll + page, v.deep()) : v.scroll > page ? v.scroll - page : 0;
        v.placed();
        return Key::kChanged;
    }
    if (ctrl && k.key == SDLK_TAB) return Key::kNotMine;  // (the editor's: the next tab)
    if (tk.types) {  // (told once its text has come: text())
        v.key_typed = tk;
        return Key::kTook;
    }
    const bool chars = tk.code && tk.code < TermKey::kEscape;
    u32 kitty, other_keys;
    {
        std::lock_guard lock(v.mu);
        kitty = v.term.kitty_keys(), other_keys = v.term.modify_other_keys();
    }
    if (chars && alt && !ctrl && kCtrlShared && !(k.mod & SDL_KMOD_GUI) && !(k.key >= SDLK_A && k.key <= SDLK_Z) && !kitty && other_keys != 2) {
        // Alt with any other key that types (Alt+., Alt+digit, Alt+/):
        // ESC and its text, as it comes (shifted as the layout has it).
        v.alt_text = true;
        return Key::kTook;
    }
    // Keys the program is not told of are the terminal's too, so that Vim's
    // keys and the editor's do not act on its tab.
    if (!type_key(v, tk)) return Key::kTook;
    v.scroll = 0;
    v.selected = false;
    if (v.far()) {  // (the guesses: Return starts again; Backspace takes back the last; any other key leaves the screen to say)
        std::lock_guard lock(v.mu);
        if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) v.guess_stop(false), v.guess_off = false;
        else if (k.key == SDLK_BACKSPACE && !ctrl && !alt && !v.guesses.empty()) v.guesses.pop_back(), ++v.guess_gen;
        else if (!v.guesses.empty()) v.guess_stop(false);
    }
    return chars && (alt || kitty || other_keys == 2) ? Key::kTookKey : Key::kTook;  // (its text not typed after it)
}

bool TermTabs::text(TermView& v, const char* text) {
    TermKey typed = std::exchange(v.key_typed, std::nullopt).value_or(TermKey{});
    if (v.vi.on) return vi_text(v, text), true;
    if (v.follow) return false;  // (nothing typed reaches tail)
    if (v.link && v.link->defmt()) {  // (a defmt channel's: 1 to 5 the lowest level shown; nothing goes to the board)
        if (text[0] >= '1' && text[0] <= '5' && !text[1]) {
            v.link->set_level(text[0] - '0');
            v.scroll = 0;
            return true;
        }
        return false;
    }
    v.scroll = 0;
    v.selected = false;
    if (std::exchange(v.alt_text, false)) {  // (Meta: ESC before it, and nothing guessed)
        type(v, std::string("\x1b") + text);
        return false;
    }
    const bool guessed = guess(v, text);  // (before it is sent: its echo may come at once)
    typed.text = text;
    if (typed.code) typed.mods &= ~static_cast<u32>(TermKey::kAlt);  // (Option's part in it done, on a Mac)
    typed.types = true;
    type_key(v, typed);
    return guessed;
}

// What is typed into a terminal on another machine, guessed where it will
// show (terminal.predict): printable characters, at the cursor or after the
// last guess, on its row; none in a full-screen program, past the row's
// end, or after a wrong guess until Return.
bool TermTabs::guess(TermView& v, const char* text) {
    if (v.keep || v.stream() || !v.far() || !host_.predict()) return false;
    std::lock_guard lock(v.mu);
    Term& t = v.term;
    if (t.alt_screen() || v.guess_off) return false;
    u32 row = t.cursor_row(), col = t.cursor_col();
    if (!v.guesses.empty()) row = v.guesses.back().row, col = v.guesses.back().col + 1;
    const u64 now = now_ns();
    bool any = false;
    const std::string_view typed(text);
    for (size_t i = 0; i < typed.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(typed.data()) + i, typed.size() - i);
        i += d.len;
        const u32 cp = d.cp;
        if (cp < 0x20 || cp == 0x7F || col + 1 >= t.cols()) return v.guess_stop(false), true;  // (not a printable character, or the row's end: the screen's own)
        v.guesses.push_back({row, col++, cp, now});
        any = true;
    }
    if (any) ++v.guess_gen;
    return any;
}

bool TermTabs::guessing(const TermView& v) { return !v.guesses.empty(); }

std::string TermTabs::predict_dump(TermView& v) {
    std::lock_guard lock(v.mu);
    std::string out = "predict:";
    for (const TermView::Guess& g : v.guesses) append_utf8(&out, g.cp);
    if (v.guesses.empty()) out += " none";
    else if (v.guess_shown) out += " (shown)";
    if (v.guess_off) out += " (off until Return)";
    out += " echo " + (v.echo_ns ? std::to_string(v.echo_ns / 1'000'000 / 100 * 100) + "+ ms" : std::string("unknown"));
    return out;
}

namespace {

// What a terminal sends a program that asked for the mouse: a button
// (0-2 left, middle, right; 64 and 65 the wheel up and down) pressed,
// released or moved with, at a cell of the screen, in SGR's form if it
// asked for that, else in X10's (which cannot say where past column 223).
std::string mouse_report(const Term& t, int button, bool release, bool motion, u32 row, u32 col, SDL_Keymod mod) {
    int b = button + (motion ? 32 : 0) + (mod & SDL_KMOD_SHIFT ? 4 : 0) + (mod & SDL_KMOD_ALT ? 8 : 0) + (mod & SDL_KMOD_CTRL ? 16 : 0);
    if (t.mouse_mode() == 9) b = button;  // (X10's own: presses alone, no keys)
    char buf[48];
    if (t.mouse_sgr()) {
        std::snprintf(buf, sizeof buf, "\x1b[<%d;%u;%u%c", b, col + 1, row + 1, release ? 'm' : 'M');
        return buf;
    }
    if (release) b = (b & ~3) | 3;  // (X10's release does not say which)
    if (col > 222 || row > 222) return {};
    return {'\x1b', '[', 'M', static_cast<char>(32 + b), static_cast<char>(33 + col), static_cast<char>(33 + row)};
}

// The screen cell under a point in a terminal's tab, if it shows the screen (not the history) and its program wants the mouse.
bool mouse_cell(TermView& v, int px, int py, int cw, int ch, u32* row, u32* col) {
    if (v.cw > 0) cw = v.cw, ch = v.ch;
    if (!v.cols || v.scroll != 0) return false;
    *col = static_cast<u32>(std::clamp((px - v.x - v.pad_x) / cw, 0, static_cast<int>(v.cols) - 1));
    const u32 at = static_cast<u32>(std::clamp((py - v.y - v.pad_y) / ch, 0, static_cast<int>(v.rows) - 1));
    std::lock_guard lock(v.mu);
    if (v.term.mouse_mode() == 0) return false;
    const u64 index = v.row_index(at), hist = v.term.history();  // (a fold above brings rows of the history into view)
    if (index != ~0ull && index < hist) return false;
    *row = index == ~0ull ? v.term.rows() - 1 : static_cast<u32>(index - hist);
    return true;
}

}  // namespace

// The cell under a point in the tab (line counted from the oldest in the history).
bool TermTabs::hit(TermView& v, int px, int py, int cw, int ch, u64* line, u32* col) {
    if (v.cw > 0) cw = v.cw, ch = v.ch;  // (as it was laid out)
    if (px < v.x || py < v.y || px >= v.x + v.area_w || py >= v.y + v.area_h || !v.cols) return false;
    const int c = std::clamp((px - v.x - v.pad_x) / cw, 0, static_cast<int>(v.cols) - 1);
    const int r = std::clamp((py - v.y - v.pad_y) / ch, 0, static_cast<int>(v.rows) - 1);
    std::lock_guard lock(v.mu);
    v.hold();  // (the line said is one of those there are now, as is what is selected: hold() moves both on)
    const u64 index = v.row_index(static_cast<u32>(r));
    *line = index != ~0ull ? index : v.term.history() + v.term.rows() - 1;
    *col = static_cast<u32>(c);
    return true;
}

bool TermTabs::cursor_px(TermView& v, int cw, int ch, int* x, int* y) {
    if (v.cw > 0) cw = v.cw, ch = v.ch;
    std::lock_guard lock(v.mu);
    if (!v.cols || v.scroll != 0 || v.ended || !v.term.cursor_visible() || v.term.cursor_col() >= v.cols) return false;
    const i64 row = v.index_row(v.term.history() + v.term.cursor_row());
    if (row < 0 || row >= static_cast<i64>(v.rows)) return false;
    *x = v.x + v.pad_x + static_cast<int>(v.term.cursor_col()) * cw;
    *y = v.y + v.pad_y + static_cast<int>(row) * ch;
    return true;
}

// A click on what is said at the right of a prompt: its output folded, or
// what is folded (or filtered) shown again. Whether it was one.
bool TermTabs::tag_click(TermView& v, int px, int py, int cw, int ch) {
    if (px < v.x + v.pad_x || py < v.y + v.pad_y) return false;
    const u32 col = static_cast<u32>((px - v.x - v.pad_x) / cw), row = static_cast<u32>((py - v.y - v.pad_y) / ch);
    std::lock_guard lock(v.mu);
    for (const TermView::Tag& g : v.tags) {
        if (g.row != row || col < g.col0 || col >= g.col1) continue;
        const std::deque<TermCommand>& cmds = v.term.commands();
        const auto it = std::ranges::find(cmds, g.id, &TermCommand::id);
        std::string why;
        if (it != cmds.end()) block_fold_one(v, static_cast<size_t>(it - cmds.begin()), 0, &why);
        v.selected = v.selecting = false;
        return true;
    }
    return false;
}

void TermTabs::mouse_down(TermView& v, const SDL_MouseButtonEvent& b, int px, int py, SDL_Keymod mod) {
    const TabLooks tl = host_.looks();
    const int cw = v.cw > 0 ? v.cw : tl.font->cell_w(), ch = v.cw > 0 ? v.ch : tl.font->cell_h();
    u64 line = 0;
    u32 col = 0;
    if (!hit(v, px, py, cw, ch, &line, &col)) return;
    if (b.button == SDL_BUTTON_LEFT && (mod & kPrimaryMod) && go_place(v, line, col)) return;  // Cmd+click on a path:line
    if (b.button == SDL_BUTTON_LEFT && !(mod & SDL_KMOD_SHIFT) && tag_click(v, px, py, cw, ch)) return;  // what is said at a prompt's right
    // A program that asked for the mouse is told of it (with Shift, it is the terminal's own: choosing text).
    u32 mrow = 0, mcol = 0;
    const int button = b.button == SDL_BUTTON_LEFT ? 0 : b.button == SDL_BUTTON_MIDDLE ? 1 : b.button == SDL_BUTTON_RIGHT ? 2 : -1;
    if (button >= 0 && !(mod & SDL_KMOD_SHIFT) && mouse_cell(v, px, py, cw, ch, &mrow, &mcol)) {
        std::string s;
        {
            std::lock_guard lock(v.mu);
            s = mouse_report(v.term, button, false, false, mrow, mcol, mod);
        }
        v.mouse_button = button;
        v.mouse_row = mrow, v.mouse_col = mcol;
        v.selected = false;
        v.send(s);
        return;
    }
    if (b.button == SDL_BUTTON_LEFT) {
        v.selecting = true;
        v.selected = false;
        v.sel_line0 = v.sel_line1 = v.anchor_line = line;
        v.sel_col0 = v.sel_col1 = v.anchor_col = col;
        if (b.clicks >= 2) {  // a word, or (three) the line
            std::lock_guard lock(v.mu);
            v.hold();
            line = v.anchor_line;
            const Term& t = v.term;
            const u64 hist = t.history();
            const TermCell* cells = line < hist ? t.history_line(line).data() : &t.at(static_cast<u32>(std::min<u64>(line - hist, t.rows() - 1)), 0);
            const u32 n = line < hist ? static_cast<u32>(t.history_line(line).size()) : t.cols();
            if (b.clicks >= 3) {
                v.sel_col0 = 0, v.sel_col1 = n;
            } else {
                auto word = [&](u32 c) {
                    if (c > 0 && (cells[c].attr & TermCell::kWideTail)) --c;  // (a wide character's right half: as the character is)
                    const u32 cp = cells[c].cp & kTermCpMask;
                    return cp > ' ' && !std::strchr("\"'`()[]{}<>,;|", static_cast<int>(cp < 0x80 ? cp : 'a'));
                };
                u32 a = std::min(col, n ? n - 1 : 0), e = a;
                while (a > 0 && word(a - 1)) --a;
                while (e < n && word(e)) ++e;
                v.sel_col0 = a, v.sel_col1 = std::max(e, a + 1);
            }
            v.selected = true;
            v.selecting = false;
        }
        if (v.selected) host_.primary_set(selected_text(v));
    } else if (b.button == SDL_BUTTON_MIDDLE) {  // (Linux: PRIMARY, what was selected last, in any program)
        std::string primary;
        paste(v, host_.primary_get(&primary) ? primary : host_.clipboard_get());
    } else if (b.button == SDL_BUTTON_RIGHT) {
        paste(v, host_.clipboard_get());
    }
}

// Cmd+click, and copy mode's gf and gx: a "path:line[:col]" (or Python's
// File "path", line N) where the click or the cursor was opens there, in a split with text. A relative path is from
// the shell's folder (as it tells it), a folder the build said it went
// into, or the folder the tab started in: the first it is in. While a wave
// tab is open, a time as a simulator prints it ("@ 306500000") sets its
// cursor.
bool TermTabs::go_place(TermView& v, u64 line, u32 col) {
    std::string text, cwd, uri;
    size_t at = std::string::npos;
    std::vector<std::string> dirs;
    {
        std::lock_guard lock(v.mu);
        const Term& t = v.term;
        const u64 hist = t.history(), end = hist + t.rows();
        if (line >= end) return false;
        // A link a program put on the text (OSC 8): its address, whatever the text says.
        if (const TermCell* cells = line < hist ? t.history_line(line).data() : &t.at(static_cast<u32>(line - hist), 0);
            col < (line < hist ? t.history_line(line).size() : t.cols()) && cells[col].link)
            uri = t.link(cells[col].link);
        auto row = [&](u64 l, u32* n) {
            *n = l < hist ? static_cast<u32>(t.history_line(l).size()) : t.cols();
            return l < hist ? t.history_line(l).data() : &t.at(static_cast<u32>(l - hist), 0);
        };
        auto wrapped = [&](u64 l) {  // (it goes on into the next row)
            u32 n = 0;
            const TermCell* cells = row(l, &n);
            return n > 0 && (cells[n - 1].attr & TermCell::kWrapped);
        };
        // The whole line, from the row it starts on to the one it ends on
        // (a long one wraps), and the byte the clicked cell is.
        u64 first = line, last = line;
        while (first > 0 && line - first < 64 && wrapped(first - 1)) --first;
        while (last + 1 < end && last - line < 64 && wrapped(last)) ++last;
        for (u64 l = first; l <= last; ++l) {
            u32 n = 0;
            const TermCell* cells = row(l, &n);
            if (l < last) n = std::min(n, t.cols());
            for (u32 c = 0; c < n; ++c) {
                if (l == line && c == col) at = text.size();
                if (cells[c].attr & TermCell::kWideTail) continue;
                if (cells[c].cp <= ' ') text += ' ';  // (line_text drops a blank at the end: one cell alone would be nothing)
                else text += Term::line_text(cells + c, 1);
            }
        }
        cwd = t.cwd();
    }
    if (!uri.empty()) {
        host_.open_link(uri, v.dir);
        return true;
    }
    // A web address printed as plain text (a server's "http://127.0.0.1:8000/"):
    // the word clicked, from its http:// or https:// to where it ends.
    if (at != std::string::npos && at < text.size()) {
        if (const std::string_view link = web_uri_over(text, at); link.starts_with("http") && link.data() + link.size() > text.data() + at) {
            host_.open_link(std::string(link), v.dir);
            return true;
        }
    }
    // The machine it is on: here, or "ssh://host" for one there.
    std::string prefix, there;
    std::string host;
    if (split_remote(v.dir, &host, &there)) prefix = v.dir.substr(0, v.dir.size() - there.size());
    const bool windows = windows_system(remote_system(v.dir));
    if (windows && at != std::string::npos) text = windows_line(text, &at);
    TextPlace place;
    if (at == std::string::npos) return false;
    const bool found = place_in_text(text, at, &place, host_.waves_open());
    if (found && place.time) return host_.go_to_time(place);
    if (windows) std::ranges::replace(place.path, '\\', '/');
    if (!cwd.empty()) dirs.push_back(prefix + cwd);
    {
        std::lock_guard lock(v.scan_mu);
        for (size_t i = v.scan_dirs.size(); i-- > 0;) dirs.push_back(v.scan_dirs[i]);
    }
    dirs.push_back(v.dir);
    const auto in_dirs = [&](const std::string& named) {
        if (named.starts_with('/')) return prefix + tidy_path(named);
        for (const std::string& d : dirs)
            if (const std::string full = prefix + tidy_path(d.substr(std::min(prefix.size(), d.size())) + "/" + named); !prefix.empty() || SDL_GetPathInfo(full.c_str(), nullptr)) return full;
        return std::string();
    };
    std::string path = found ? in_dirs(place.path) : std::string();
    // (No such file: a path with spaces in it, "My Project/src/a.c:3", the
    // shortest that is one. Here only: another machine's is not looked at.)
    if (prefix.empty() && (path.empty() || !SDL_GetPathInfo(path.c_str(), nullptr)))
        for (const TextPlace& wider : places_with_spaces(text, at))
            if (const std::string full = in_dirs(wider.path); !full.empty() && SDL_GetPathInfo(full.c_str(), nullptr)) {
                host_.go_to(full, wider.line, wider.col);
                return true;
            }
    if (!found) return false;
    if (!place.path.starts_with('/')) {
        if (path.empty() && place.path.find('/') == std::string::npos) {  // (a bare name: the project's one file of it, once the build's scan has listed them)
            std::lock_guard lock(v.scan_mu);
            if (v.scan_files) path = file_named(*v.scan_files, place.path);
        }
    }
    if (prefix.empty() && (path.empty() || !SDL_GetPathInfo(path.c_str(), nullptr))) {  // (printed somewhere else: a container's, CI's; mapped to the project's)
        path = host_.map_path(place.path.starts_with('/') ? tidy_path(place.path) : place.path);
    }
    if (path.empty() || (prefix.empty() && !SDL_GetPathInfo(path.c_str(), nullptr))) return false;  // (not a file: the click is a click)
    host_.go_to(path, place.line, place.col);
    return true;
}

bool TermTabs::mouse_motion(std::span<TermView* const> on_show, int px, int py, bool left, SDL_Keymod mod, bool* changed) {
    *changed = false;
    const TabLooks tl = host_.looks();
    const int cw = tl.font->cell_w(), ch = tl.font->cell_h();
    // A program that asked to be told of moves: with a button held (1002), or any (1003), as the mouse comes to another cell.
    for (TermView* const vp : on_show) {
        TermView& v = *vp;
        const bool held = v.mouse_button >= 0;
        if (!held && (px < v.x || py < v.y || px >= v.x + v.area_w || py >= v.y + v.area_h)) continue;
        u32 row = 0, col = 0;
        if (!mouse_cell(v, px, py, cw, ch, &row, &col)) continue;
        std::string s;
        {
            std::lock_guard lock(v.mu);
            const u32 mode = v.term.mouse_mode();
            if ((mode == 1002 && held) || mode == 1003) {
                if (row == v.mouse_row && col == v.mouse_col) return true;
                s = mouse_report(v.term, held ? v.mouse_button : 3, false, true, row, col, mod);
            }
        }
        if (s.empty()) {
            if (held) return true;  // (a press it was told of: the drag is not choosing text)
            continue;
        }
        v.mouse_row = row, v.mouse_col = col;
        v.send(s);
        return true;
    }
    if (!left) return false;
    for (TermView* const vp : on_show) {
        TermView& v = *vp;
        if (!v.selecting) continue;
        TermView* over = nullptr;
        u64 line = 0;
        u32 col = 0;
        for (TermView* const o : on_show)
            if (hit(*o, px, py, cw, ch, &line, &col)) {
                over = o;
                break;
            }
        if (over != vp) return true;
        // From where the press was to here, whichever way round.
        v.selected = true;
        const bool before = line < v.anchor_line || (line == v.anchor_line && col < v.anchor_col);
        if (before) v.sel_line0 = line, v.sel_col0 = col, v.sel_line1 = v.anchor_line, v.sel_col1 = v.anchor_col + 1;  // (with the cell pressed on)
        else v.sel_line0 = v.anchor_line, v.sel_col0 = v.anchor_col, v.sel_line1 = line, v.sel_col1 = col + 1;
        *changed = true;
        return true;
    }
    return false;
}

void TermTabs::mouse_up(std::span<TermView* const> on_show, int px, int py, SDL_Keymod mod) {
    const TabLooks tl = host_.looks();
    const int cw = tl.font->cell_w(), ch = tl.font->cell_h();
    for (TermView* const vp : on_show) {
        TermView& v = *vp;
        if (std::exchange(v.selecting, false) && v.selected) host_.primary_set(selected_text(v));
        if (v.mouse_button < 0) continue;
        // The button let go of, where the mouse is now (on the screen, as the press was).
        const int button = std::exchange(v.mouse_button, -1);
        u32 row = v.mouse_row, col = v.mouse_col;
        mouse_cell(v, px, py, cw, ch, &row, &col);
        std::string s;
        {
            std::lock_guard lock(v.mu);
            const u32 mode = v.term.mouse_mode();
            if (mode && mode != 9) s = mouse_report(v.term, button, true, false, row, col, mod);
        }
        if (!s.empty()) v.send(s);
    }
}

bool TermTabs::wheel(TermView& v, float wy, int px, int py, SDL_Keymod mod) {
    const TabLooks tl = host_.looks();
    const int cw = v.cw > 0 ? v.cw : tl.font->cell_w(), ch = v.cw > 0 ? v.ch : tl.font->cell_h();
    // A program that asked for the mouse: the wheel's notches, as buttons 64 (up) and 65 (down).
    u32 mrow = 0, mcol = 0;
    if (mouse_cell(v, px, py, cw, ch, &mrow, &mcol)) {
        v.wheel_left += wy;
        std::string s;
        {
            std::lock_guard lock(v.mu);
            for (; v.wheel_left >= 1 || v.wheel_left <= -1; v.wheel_left -= v.wheel_left > 0 ? 1.0f : -1.0f)
                s += mouse_report(v.term, v.wheel_left > 0 ? 64 : 65, false, false, mrow, mcol, mod);
        }
        if (!s.empty()) v.send(s);
        return false;
    }
    // (A touchpad's small moves: what is less than a row is kept for the next, unless it turns back.)
    if (v.rows_left * wy < 0) v.rows_left = 0;
    v.rows_left += wy * 3;
    const int n = static_cast<int>(v.rows_left);
    v.rows_left -= static_cast<float>(n);
    if (n == 0) return false;
    bool alt, app_keys;
    {
        std::lock_guard lock(v.mu);
        alt = v.term.alt_screen();
        app_keys = v.term.app_cursor_keys();
        if (!alt) {
            v.hold();
            v.scroll = static_cast<u64>(std::clamp<i64>(static_cast<i64>(v.scroll) + n, 0, static_cast<i64>(v.deep())));
            v.placed();
        }
    }
    if (alt) {  // a full-screen program (less, an editor): the wheel is its arrows
        std::string s;
        for (int k = 0; k < std::abs(n); ++k) s += std::string(app_keys ? "\x1bO" : "\x1b[") + (n > 0 ? 'A' : 'B');
        v.send(s);
    }
    return true;
}

// ---------------------------------------------------------------- its shell's commands

// The prompt before (by -1) or after (by 1) the one gone to last (at
// first, the cursor's), gone to: at the view's top, as far as the view goes
// (one on the screen: the view is the screen), its mark the accent. Going
// on past the last, the view is back at the screen.
bool TermTabs::prompt_step(TermView& v, int by, std::string* why) {
    std::lock_guard lock(v.mu);
    v.hold();
    const Term& t = v.term;
    const std::deque<TermCommand>& cmds = t.commands();
    if (t.alt_screen()) return *why = "A full-screen program is in front", false;
    if (cmds.empty()) return *why = t.marked() ? "No prompt is kept" : "The shell marks no prompts (blit's shell integration, or the shell's own)", false;
    const u64 gone = t.lines_gone(), hist = t.history();
    // (From the prompt gone to last, while it is kept; else from the cursor's line.)
    const bool from_chosen = v.chosen >= 0 && static_cast<size_t>(v.chosen) < cmds.size() && cmds[static_cast<size_t>(v.chosen)].prompt == v.chosen_line;
    const u64 top = from_chosen ? v.chosen_line : gone + hist + t.cursor_row();
    i64 to = -1;
    if (by < 0) {
        for (size_t i = cmds.size(); i-- > 0;)
            if (cmds[i].prompt < top && cmds[i].prompt >= gone) {
                to = static_cast<i64>(i);
                break;
            }
    } else {
        for (size_t i = 0; i < cmds.size(); ++i)
            if (cmds[i].prompt > top && from_chosen) {
                to = static_cast<i64>(i);
                break;
            }
    }
    if (to < 0) {
        if (by > 0) v.scroll = 0, v.chosen = -1;
        return *why = by < 0 ? "No prompt before this one" : "No prompt after this one", false;
    }
    v.top_at(cmds[static_cast<size_t>(to)].prompt - gone);
    v.placed();
    v.chosen = to;
    v.chosen_line = cmds[static_cast<size_t>(to)].prompt;
    v.selected = false;
    return true;
}

// What a command printed, from its output's first line to the line before
// its end (or the next prompt, or the cursor), selected, its start brought
// into view: the command gone to last, else the last one that printed.
bool TermTabs::select_output(TermView& v, std::string* why) {
    std::lock_guard lock(v.mu);
    v.hold();
    const Term& t = v.term;
    const std::deque<TermCommand>& cmds = t.commands();
    if (cmds.empty()) return *why = t.marked() ? "No command is kept" : "The shell marks no commands (blit's shell integration, or the shell's own)", false;
    i64 which = -1;
    if (v.chosen >= 0 && static_cast<size_t>(v.chosen) < cmds.size() && cmds[static_cast<size_t>(v.chosen)].prompt == v.chosen_line) which = v.chosen;
    for (size_t i = cmds.size(); which < 0 && i-- > 0;)
        if (cmds[i].output != ~0ull && cmds[i].ended) which = static_cast<i64>(i);
    for (size_t i = cmds.size(); which < 0 && i-- > 0;)
        if (cmds[i].output != ~0ull) which = static_cast<i64>(i);
    if (which < 0) return *why = "No command has printed anything", false;
    const TermCommand& m = cmds[static_cast<size_t>(which)];
    if (m.output == ~0ull) return *why = "That command printed nothing", false;
    const u64 gone = t.lines_gone(), hist = t.history();
    u64 end = m.end;  // (the line after its output)
    if (end == ~0ull) end = static_cast<size_t>(which) + 1 < cmds.size() ? cmds[static_cast<size_t>(which) + 1].prompt : gone + hist + t.cursor_row() + 1;
    if (m.output < gone || end <= m.output) return *why = end <= m.output ? "That command printed nothing" : "Its output has gone from the history", false;
    v.selected = true;
    v.selecting = false;
    v.sel_line0 = m.output - gone, v.sel_col0 = 0;
    v.sel_line1 = end - 1 - gone, v.sel_col1 = t.cols();
    // (Folded: its prompt's, which says so, selected; what is copied is all of it.)
    u64 see = v.sel_line0;
    v.blocks.update(t);
    if (v.blocks.hidden(see))
        if (u64 a = 0, b = 0; term_head_rows(t, static_cast<size_t>(which), &a, &b)) see = a;
    if (const i64 row = v.index_row(see); row < 0 || row >= static_cast<i64>(t.rows())) v.top_at(see);
    v.placed();
    return true;
}

// (v.mu held.) A command as it is now: its line, its output, how it went.
static void block_take(const TermView& v, size_t which, TermBlock* out) {
    const Term& t = v.term;
    const TermCommand& c = t.commands()[which];
    *out = TermBlock{};
    out->id = c.id;
    out->line = term_command_line(t, c);
    out->running = !c.ended;
    out->exit = c.exit;
    out->took_ns = c.took_ns();
    u64 a = 0, b = 0;
    if (term_output_rows(t, which, &a, &b, &out->cut)) out->text = term_lines_text(t, a, b);
    if (const TermBlocks::Fold* f = v.blocks.find(c.id); f && f->filter) out->filter = f->filter->typed();
}

bool TermTabs::fold(TermView& v, std::string* why) {
    std::lock_guard lock(v.mu);
    if (!block_fold(v, 0, why)) return false;
    if (v.vi.on) vi_settle(v);
    return true;
}

u64 TermTabs::fold_long(TermView& v, u64 over) {
    std::lock_guard lock(v.mu);
    const u64 n = blocks_fold_long(v, over ? over : v.term.rows());
    if (n && v.vi.on) vi_settle(v);
    return n;
}

bool TermTabs::unfold_all(TermView& v) {
    std::lock_guard lock(v.mu);
    if (!v.blocks.any()) return false;
    const u64 keep = v.vi.on ? vi_index(v.term, v.vi.line) : v.blocks.index(v.top_place());
    blocks_change(v, keep, false, [&] { v.blocks.open_all(); });
    if (v.vi.on) vi_settle(v);
    return true;
}

bool TermTabs::block(TermView& v, TermBlock* out, std::string* why) {
    std::lock_guard lock(v.mu);
    const i64 which = block_at(v, why);
    if (which < 0) return false;
    block_take(v, static_cast<size_t>(which), out);
    return true;
}

bool TermTabs::block_like(TermView& v, const std::string& line, u64 not_id, TermBlock* out) {
    std::lock_guard lock(v.mu);
    const std::deque<TermCommand>& cmds = v.term.commands();
    u64 a = 0, b = 0;
    for (size_t i = cmds.size(); i-- > 0;)
        if (cmds[i].id != not_id && cmds[i].ended && term_command_line(v.term, cmds[i]) == line && term_output_rows(v.term, i, &a, &b)) {
            block_take(v, i, out);
            return true;
        }
    return false;
}

bool TermTabs::filter(TermView& v, u64 id, const std::string& typed, std::string* why) {
    std::shared_ptr<const TermFilter> f;
    if (!typed.empty() && !(f = TermFilter::make(typed, why))) return false;
    std::lock_guard lock(v.mu);
    const std::deque<TermCommand>& cmds = v.term.commands();
    const auto it = std::ranges::find(cmds, id, &TermCommand::id);
    u64 a = 0, b = 0;
    if (it == cmds.end() || !term_head_rows(v.term, static_cast<size_t>(it - cmds.begin()), &a, &b)) return *why = "That command has gone from the history", false;
    blocks_change(v, a, !f, [&] {
        if (f) v.blocks.fold(id, f);
        else v.blocks.open(id);
    });
    if (v.vi.on) vi_settle(v);
    return true;
}

// ---------------------------------------------------------------- for the tests

// The blocks in the view: what is said at each prompt's right, "ROW text"
// (a time as its unit alone: how long it took is not the same twice).
std::string TermTabs::blocks_dump(TermView& v) {
    std::lock_guard lock(v.mu);
    v.hold();
    std::string out;
    if (v.term.commands().empty()) return "none";
    v.blocks.update(v.term);
    for (const BlockTag& g : block_tags(v, v.term.rows(), v.term.cols(), host_.command_times())) {
        const std::string timed = g.took.empty() ? "" : g.fold.empty() ? "timed" : ", timed";
        out += (out.empty() ? "" : " | ") + std::to_string(g.row) + " " + (g.fold.empty() ? "" : g.fold.substr(4)) + timed + (g.selected ? " selected" : "");
    }
    return out.empty() ? "nothing said" : out;
}

// Its commands as its shell marked them: "prompt ROW > ROW = CODE", rows
// from the screen's top (less than 0: in the history); the one gone to
// last with a * after it; and the links on the screen: "link ROW:COL URI".
std::string TermTabs::marks_dump(TermView& v) {
    std::lock_guard lock(v.mu);
    v.hold();
    const Term& t = v.term;
    const i64 screen = static_cast<i64>(t.lines_gone() + t.history());
    std::string out;
    auto row = [&](u64 l) { return std::to_string(static_cast<i64>(l) - screen); };
    for (size_t i = 0; i < t.commands().size(); ++i) {
        const TermCommand& m = t.commands()[i];
        out += (out.empty() ? "" : " | ") + std::string("prompt ") + row(m.prompt);
        if (m.input != ~0ull) out += " $ " + row(m.input) + ":" + std::to_string(m.input_col);
        if (m.output != ~0ull) out += " > " + row(m.output);
        if (m.ended) out += " = " + (m.exit < 0 ? std::string("?") : std::to_string(m.exit));
        if (static_cast<i64>(i) == v.chosen) out += " *";
    }
    for (u32 r = 0; r < t.rows(); ++r)
        for (u32 c = 0; c < t.cols(); ++c)
            if (t.at(r, c).link && (c == 0 || t.at(r, c - 1).link != t.at(r, c).link)) out += (out.empty() ? "" : " | ") + std::string("link ") + std::to_string(r) + ":" + std::to_string(c) + " " + t.link(t.at(r, c).link);
    if (v.selected) out += (out.empty() ? "" : " | ") + std::string("selected ") + std::to_string(static_cast<i64>(v.sel_line0) - static_cast<i64>(t.history())) + "-" + std::to_string(static_cast<i64>(v.sel_line1) - static_cast<i64>(t.history()));
    return out.empty() ? "none" : out;
}


// The screen, its non-empty rows joined by "|", and the cursor.
std::string TermTabs::dump(TermView& v) {
    std::lock_guard lock(v.mu);
    v.hold();
    std::string out;
    for (u32 r = 0; r < v.term.rows(); ++r) {
        const std::string t = v.term.row_text(r);
        if (!t.empty()) out += (out.empty() ? "" : "|") + t;
    }
    out += " @" + std::to_string(v.term.cursor_row()) + "," + std::to_string(v.term.cursor_col()) + " " + std::to_string(v.term.rows()) + "x" +
           std::to_string(v.term.cols()) + (v.scroll ? " back " + std::to_string(v.scroll) : "") + (v.ended ? " ended " + std::to_string(v.status.load()) : "");
    // Copy mode: its cursor (its row from the screen's top, less than 0 in
    // the history), visual mode, what is selected, the search being typed and what it said.
    if (v.vi.on) {
        const Term& t = v.term;
        out += " copy " + std::to_string(static_cast<i64>(vi_index(t, v.vi.line)) - static_cast<i64>(t.history())) + "," + std::to_string(v.vi.col);
        if (v.vi.visual) out += v.vi.visual == 2 ? " V" : " v";
        if (v.selected)
            out += " sel " + std::to_string(static_cast<i64>(v.sel_line0) - static_cast<i64>(t.history())) + ":" + std::to_string(v.sel_col0) + "-" +
                   std::to_string(static_cast<i64>(v.sel_line1) - static_cast<i64>(t.history())) + ":" + std::to_string(v.sel_col1);
        if (v.vi.prompt) out += std::string(" ") + (v.vi.back ? "?" : "/") + v.vi.typed;
        if (!v.vi.said.empty()) out += " [" + v.vi.said + "]";
    }
    if (v.broadcast) out += " broadcast";
    // Its pictures: each one's size, and its row (on the screen: less than 0, in the history) and column.
    for (const TermPicture& p : v.term.pictures()) {
        const i64 row = p.alt ? static_cast<i64>(p.line) : static_cast<i64>(p.line - v.term.lines_gone()) - static_cast<i64>(v.term.history());
        out += " picture " + std::to_string(p.w) + "x" + std::to_string(p.h) + "@" + std::to_string(row) + "," + std::to_string(p.col);
    }
    // A search's matches lit in the view: row:columns, the one chosen marked *.
    if (host_.find_key(v.doc)) {
        std::vector<TermLit> found;
        const Term& t = v.term;
        lit_rows(v, t.rows(), t.cols(), &found);
        for (const TermLit& m : found) out += " lit " + std::to_string(m.row) + ":" + std::to_string(m.col0) + "-" + std::to_string(m.col1) + (m.chosen ? "*" : "");
    }
    return out;
}

// The rows of the screen whose every cell with something in it is dim
// (blit's own lines among a program's: a serial tab's decoded crash),
// joined by "|"; a row dim and not dim at once, with "(part dim)" after it.
std::string TermTabs::drawn_dump(TermView& v) {
    std::lock_guard lock(v.mu);
    std::string out;
    for (u32 r = 0; v.cols && r < v.rows && static_cast<size_t>(r + 1) * v.cols <= v.box.cells.size(); ++r) {
        std::string row;
        for (u32 c = 0; c < v.cols; ++c) {
            const u32 slot = v.box.cells[static_cast<size_t>(r) * v.cols + c] & 0x1FFF;
            row += slot == 0 ? ' ' : slot < Font::kFaces * 128 ? static_cast<char>(slot & 127) : '#';
        }
        while (!row.empty() && row.back() == ' ') row.pop_back();
        out += (r ? "|" : "") + row;
    }
    while (!out.empty() && out.back() == '|') out.pop_back();
    return out;
}

std::string TermTabs::dim_dump(TermView& v) {
    std::lock_guard lock(v.mu);
    std::string out;
    for (u32 r = 0; r < v.term.rows(); ++r) {
        u32 dim = 0, plain = 0;
        for (u32 c = 0; c < v.term.cols(); ++c) {
            const TermCell& cell = v.term.at(r, c);
            if (cell.cp == ' ' || cell.cp == 0) continue;
            ++((cell.attr & TermCell::kDim) ? dim : plain);
        }
        if (dim) out += (out.empty() ? "" : "|") + v.term.row_text(r) + (plain ? " (part dim)" : "");
    }
    return out.empty() ? "none dim" : out;
}

bool TermTabs::shows(TermView& v, const std::string& text) {
    std::lock_guard lock(v.mu);
    for (u32 r = 0; r < v.term.rows(); ++r)
        if (v.term.row_text(r).find(text) != std::string::npos) return true;
    return false;
}

bool TermTabs::last_row_is(TermView& v, const std::string& text) {
    std::lock_guard lock(v.mu);
    for (u32 r = v.term.rows(); r-- > 0;) {
        std::string row = v.term.row_text(r);
        while (!row.empty() && row.back() == ' ') row.pop_back();
        while (!row.empty() && row.front() == ' ') row.erase(0, 1);
        if (row.empty()) continue;
        return row == text;
    }
    return false;
}

// The first place this text shows (its first letter): on the screen, else
// in the history, scrolled to the top of the view. A long line a wrap went
// on across rows is looked in whole, as Cmd+click reads it.
bool TermTabs::text_at(TermView& v, const std::string& text, float* x, float* y) {
    u32 row = 0, col = 0;
    bool found = false;
    {
        std::lock_guard lock(v.mu);
        v.scroll = 0;
        const Term& t = v.term;
        const u64 hist = t.history(), end = hist + t.rows();
        auto cells_of = [&](u64 l, u32* n) {
            *n = l < hist ? static_cast<u32>(std::min<size_t>(t.history_line(l).size(), t.cols())) : t.cols();
            return l < hist ? t.history_line(l).data() : &t.at(static_cast<u32>(l - hist), 0);
        };
        u64 at_index = 0;
        u64 in_history = end;  // (the first found there, if none is on the screen)
        u32 history_col = 0;
        std::string line;
        std::vector<std::pair<u64, u32>> cell_of;  // (each byte of the line: its row and column)
        for (u64 first = 0; first < end && !found;) {
            line.clear(), cell_of.clear();
            u64 l = first;
            for (;; ++l) {
                u32 n = 0;
                const TermCell* cells = cells_of(l, &n);
                for (u32 c = 0; c < n; ++c) {
                    if (cells[c].attr & TermCell::kWideTail) continue;
                    if (cells[c].cp <= ' ') line += ' ';
                    else line += Term::line_text(cells + c, 1);
                    cell_of.resize(line.size(), {l, c});
                }
                if (l + 1 >= end || l - first >= 64 || !n || !(cells[n - 1].attr & TermCell::kWrapped)) break;
            }
            first = l + 1;
            const size_t at = line.find(text);
            if (at == std::string::npos) continue;
            const auto [r, c] = cell_of[at];
            if (r >= hist) at_index = r, col = c, found = true;
            else if (in_history == end) in_history = r, history_col = c;
        }
        if (!found && in_history != end) at_index = in_history, col = history_col, found = true, v.top_at(at_index), v.placed();
        const i64 at_row = found ? v.index_row(at_index) : 0;  // (one a fold leaves out is nowhere)
        if (at_row < 0 || at_row >= static_cast<i64>(t.rows())) return false;
        row = static_cast<u32>(at_row);
    }
    if (!found || !v.cols) return false;
    const TabLooks tl = host_.looks();
    const int cw = v.cw > 0 ? v.cw : tl.font->cell_w(), ch = v.cw > 0 ? v.ch : tl.font->cell_h();
    *x = static_cast<float>(v.x + v.pad_x + static_cast<int>(col) * cw + cw / 2);
    *y = static_cast<float>(v.y + v.pad_y + static_cast<int>(row) * ch + ch / 2);
    return true;
}

// ---------------------------------------------------------------- its lines as text

// The history and the screen as text: a row a wrap made goes on into the
// next (its blanks kept, but not a pad a wide character left), others end
// with a line break after their last character; blank lines at the end are
// left off. Nothing is taken while they are as they were.
bool TermTabs::lines(TermView& v, TermLines* out, size_t most) {
    std::lock_guard lock(v.mu);
    v.hold();
    const Term& t = v.term;
    const u64 hist = t.history(), n = hist + t.rows();
    const auto width = [&](u64 i) { return i < hist ? static_cast<u32>(t.history_line(i).size()) : t.cols(); };
    const bool same = t.generation() == out->gen && t.cols() == out->cols && t.alt_screen() == out->alt;
    u64 from = 0;
    if (most != ~size_t{0}) {
        if (same) return false;
        from = n;
        for (size_t cells = 0; from > 0 && (cells += width(from - 1) + 1) <= most;) --from;
    }
    const u64 last = v.row_index(t.rows() - 1), below = last == ~0ull ? n : last + 1;
    out->below = below - std::min(from, below);
    if (same) return false;
    out->gen = t.generation();
    out->cols = t.cols();
    out->alt = t.alt_screen();
    out->first = (t.alt_screen() ? 0 : t.lines_gone()) + from;
    out->text.clear();
    out->rows.resize(n - from);
    size_t kept = 0;  // (the text up to the last line with something on it)
    for (u64 i = from; i < n; ++i) {
        out->rows[i - from] = out->text.size();
        const TermCell* cells = i < hist ? t.history_line(i).data() : &t.at(static_cast<u32>(i - hist), 0);
        const u32 w = width(i);
        const bool wrapped = w && (cells[w - 1].attr & TermCell::kWrapped);
        size_t end = out->text.size();
        for (u32 c = 0; c < w; ++c) {
            if ((cells[c].attr & TermCell::kWideTail) || (c == w - 1 && (cells[c].attr & TermCell::kPad))) continue;
            if ((cells[c].attr & TermCell::kHidden) || (cells[c].cp & kTermCpMask) < 0x20) out->text += ' ';
            else term_append_utf8(&out->text, cells[c].cp);  // (with its marks)
            if (cells[c].cp != ' ') end = out->text.size();
        }
        if (!wrapped) out->text.resize(end);
        if (out->text.size() > out->rows[i - from]) kept = out->text.size();
        if (!wrapped) out->text += '\n';
    }
    out->text.resize(kept);
    for (u64& r : out->rows) r = std::min<u64>(r, kept);
    return true;
}

// Scrolled so that the row is on show (in the middle of the view, if it
// was not); ~0, or a row gone from the history: back to the screen.
void TermTabs::view_line(TermView& v, u64 line, bool near_top) {
    std::lock_guard lock(v.mu);
    v.hold();
    const Term& t = v.term;
    const u64 first = t.alt_screen() ? 0 : t.lines_gone(), rows = t.rows();
    if (line == ~0ull || line < first) {
        v.scroll = 0;
        return;
    }
    const u64 at = std::min(line - first, t.history() + rows - 1);
    v.show_index(at);  // (a fold it is in opens)
    if (const i64 row = v.index_row(at); row < 0 || row >= static_cast<i64>(rows)) {
        const u64 above = near_top ? std::min<u64>(2, rows / 4) : rows / 2, place = v.blocks.places(at), deep = v.deep();
        v.scroll = deep - std::min(place > above ? place - above : 0, deep);
    }
    v.placed();
}

bool TermTabs::time_cursor_line(TermView& v, u64* line) {
    std::lock_guard lock(v.mu);
    v.hold();
    if (v.vi.on) return *line = v.vi.line, true;
    if (!v.selected) return false;
    *line = vi_gone(v.term) + v.sel_line0;
    return true;
}

void TermTabs::time_mark_line(TermView& v, u64 line) {
    {
        std::lock_guard lock(v.mu);
        const Term& t = v.term;
        if (v.vi.on) {
            v.vi.line = line;
            v.vi.col = 0;
            vi_settle(v);
            return;
        }
        v.hold();
        const u64 first = vi_gone(t);
        if (line < first || line - first >= t.history() + t.rows()) return;
        v.selecting = false, v.selected = true;
        v.sel_line0 = v.sel_line1 = line - first;
        v.sel_col0 = 0, v.sel_col1 = t.cols();
    }
    view_line(v, line);
}

// For the tests' driver: a terminal tab's screen, as JSON members (its
// size, its rows as text), after a comma.
std::string TermTabs::state_json(TermView& v) {
    std::string out;
    std::lock_guard lock(v.mu);
    const Term& t = v.term;
    out += ",\"size\":\"" + std::to_string(t.rows()) + "x" + std::to_string(t.cols()) + "\",\"rows\":[";
    for (u32 r = 0; r < t.rows(); ++r) {
        if (r) out += ',';
        json::quote(out, t.row_text(r));
    }
    out += ']';
    return out;
}

}  // namespace blit

#pragma once
// The terminal tabs: each a program under a pseudo-terminal (or on another
// machine through blit's agent, or a serial port's device, or a board's
// stream), its screen, and how it is drawn and typed into (termtabs.cpp).
// This is what they show and what they are asked; the app around them
// (appterm.cpp) has the tabs, the splits (the terminals' split along the
// bottom among them), the Python console's tab, the main loop, and takes
// what they have to say (sync) to the build and the Problems tab. It is
// the Host: what they ask of it.
//
// A tab's view (TermView) is the app's to keep, with its tab; it is opaque
// to it, and given back here to be drawn and asked. What a program writes
// wakes the main loop as Wake::kTerm.
#include <SDL3/SDL_events.h>

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"
#include "crashscan.hpp"
#include "forward.hpp"
#include "look.hpp"
#include "ninjaprogress.hpp"

namespace blit {

class LinkTab;
class Renderer;
class SerialTab;
class StreamTab;
enum class SerialReturn : u8;
struct BuildMatchers;
struct FrameDesc;
struct KeptInfo;
struct LineWait;
struct LinkSpec;
struct SerialConfig;
struct SerialPortId;
struct TermKey;
struct TermView;

// A terminal's stored lines (its history and its screen) as text, a line
// as the program wrote it (the rows a wrap made joined again): where each
// row starts in it, the first row's number (as the terminal counts its
// lines: it stays as lines go off the top), the row below the view, and
// what they were taken from (TermTabs::lines).
struct TermLines {
    std::string text;
    std::vector<u64> rows;
    u64 first = 0, below = 0, gen = ~0ull;
    u32 cols = 0;
    bool alt = false;
};
// A match lit in a terminal's view: on a row of it, columns [col0, col1).
struct TermLit {
    u32 row = 0, col0 = 0, col1 = 0;
    bool chosen = false;
};

// A command of a terminal's shell (its marks, OSC 133), as it is now: what
// was typed, what it printed (as lines, those the width wrapped whole), how
// it went; cut: the start of its output has gone from the history.
struct TermBlock {
    u64 id = 0;
    std::string line, text;
    std::string filter;  // (the filter on its output, "" for none)
    bool running = false, cut = false;
    int exit = -1;
    u64 took_ns = 0;
};

class TermTabs {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        // The clipboard.
        virtual void clipboard_set(const std::string& text) = 0;
        virtual std::string clipboard_get() = 0;
        // Text a terminal's program sent for the clipboard (OSC 52): put
        // there, asked about, or not, as terminal.osc52 says.
        virtual void clipboard_from_program(const std::string& text) = 0;
        // Linux's PRIMARY selection: what is selected put there, and what a
        // click of the middle button pastes. False where there is none
        // (another system, or editor.primary_selection off).
        virtual void primary_set(const std::string& text) = 0;
        virtual bool primary_get(std::string* text) = 0;
        // A search's matches lit in tab `doc` (0: none), and those in its
        // view's rows (first: the line at its top, counted as the search does).
        virtual u64 find_key(u64 doc) = 0;
        virtual void find_lit(u64 doc, u64 first, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) = 0;
        // Cmd+click on a place a program printed: a file opened there; a
        // time, the wave tab's cursor there (while one is open).
        virtual void go_to(const std::string& path, u32 line, u32 col) = 0;
        // A path printed that is not here, as the project's file (paths.map; pathmap.hpp): "" if none.
        virtual std::string map_path(const std::string& path) = 0;
        virtual bool waves_open() = 0;
        virtual bool go_to_time(const TextPlace& time) = 0;
        // Cmd+click on a link a program put on its text (OSC 8): its
        // address, and the folder the terminal is in (ssh://host/... there).
        virtual void open_link(const std::string& uri, const std::string& dir) = 0;
        // A paste of several lines into a program that has not asked for
        // bracketed paste: asked about first (terminal.paste_confirm), and
        // given back to paste_text once chosen. False: pasted at once.
        virtual bool paste_ask(const TermView& v, const std::string& text) = 0;
        // What is typed into a terminal that broadcasts, to the others that do.
        virtual void broadcast(const TermView& from, std::string_view bytes) = 0;
        virtual void broadcast_key(const TermView& from, const TermKey& k) = 0;  // (each told as its own program asked)
        // Predictive echo for a terminal on another machine (terminal.predict): 0 off, 1 once echoes are slow, 2 on.
        virtual int predict() { return 1; }
        // How many lines a terminal keeps above its screen (terminal.scrollback).
        virtual size_t scrollback() { return 10000; }
        // How long each command took said beside its prompt
        // (terminal.command_times); an output of more lines than this folded
        // as its command ends (terminal.fold_over; 0: none is).
        virtual bool command_times() { return true; }
        virtual u64 fold_over() { return 0; }
    };

    TermTabs(Host& host, Renderer& gpu);
    TermTabs(const TermTabs&) = delete;
    TermTabs& operator=(const TermTabs&) = delete;

    // A terminal's grid in a pane's text area w x h (pixels), with half a
    // cell at each side; false (and the sizes untouched) when the area is
    // too small to hold one.
    static bool grid(int w, int h, int cw, int ch, u32* cols, u32* rows);

    // What a new terminal runs, where, and how large it starts.
    struct Start {
        std::string dir;           // the folder (ssh://host/... for one on another machine)
        std::string command;       // a command's (a build's): run by the user's shell, its tab kept when it ends; none, a login shell
        std::string title;         // its name, whatever its program calls itself
        std::string hint;          // shown dimmed on its first line
        bool console = false;      // the Python console's
        bool integrate = false;    // (a login shell's) started with blit's shell integration (shellint.hpp)
        std::string shell_dir;     // (and its files written here, for a shell on this machine)
        // A follow-file tab's: the file (its path there, for one on another
        // machine), read as it grows by `tail -F` from byte `follow_from`
        // (0: its last 64 KB, from a line's start), into a terminal kept
        // for reading.
        std::string follow;
        u64 follow_from = 0;
        std::vector<std::string> env;  // the project's ("NAME=value", projenv.hpp): a shell has them, a command's line exports them first
        // A command's tokens ("GH_TOKEN=...", tokens.hpp): given to it in
        // its environment only, never on its line, and not kept.
        std::vector<std::string> secret_env;
        std::vector<std::string> path_after;  // (a command's: folders put after its PATH, the login shell's)
        std::vector<std::string> path_before;  // (a command's: folders put before it: blit's warm vivado, apptcl.cpp)
        std::shared_ptr<const BuildMatchers> matchers;  // (a command's output read for problems with these,)
        const CrashOptions* crash = nullptr;            // (and for crash dumps, decoded so)
        u32 cols = 80, rows = 24;
        // (On this machine) its program outlives blit (termkeep.hpp), to be
        // joined again by a window with the folder `root` open, and ends
        // once idle for idle_s seconds with no blit (0: it does not).
        bool outlives = false;
        std::string root;
        u64 idle_s = 0;
    };
    // Started: here, a pty and its program now; there, on the reader's
    // thread. Null, and why, if it could not start.
    std::shared_ptr<TermView> open(const Start& s, std::string* why);
    // One kept running since another blit, joined (`s`: its matchers, crash
    // options and size).
    std::shared_ptr<TermView> open_kept(const KeptInfo& k, const Start& s);
    // A serial monitor's (serialtab.hpp), and a board's stream's (linktab.hpp),
    // started from `dir` (where Cmd+click on a place it prints looks).
    std::shared_ptr<TermView> open_serial(const std::string& dir, const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash, bool lent = false);
    std::shared_ptr<TermView> open_link(const std::string& dir, LinkSpec spec, SerialReturn ret, const CrashOptions& crash);

    static void set_doc(TermView& v, u64 doc);  // its tab's id (once it has a tab)
    static u64 doc(const TermView& v);

    // What it is.
    static const std::string& folder(const TermView& v);  // where it was started (ssh://host/... there)
    static const std::string& host(const TermView& v);    // the machine it runs on ("": this one)
    static std::shared_ptr<SerialTab> serial(const TermView& v);
    static std::shared_ptr<LinkTab> link(const TermView& v);
    static std::shared_ptr<StreamTab> stream(const TermView& v);
    static bool keep(const TermView& v);     // a command's: kept when it ends
    static bool python(const TermView& v);   // the Python console's
    static bool ended(const TermView& v);
    static u64 memory_bytes(TermView& v);  // its screen and the lines it keeps above it, about (the performance HUD)
    static bool lasting(const TermView& v);  // it runs on when blit goes: run by an agent there, or kept here
    static bool joined(const TermView& v);   // it was running before this blit, which joined it (open_kept)
    // One kept here (termkeep.hpp): its number ("": it is not); the folder
    // it is joined again with, and how long it may be idle, as they are now;
    // its tab about to go with blit, and its program not (any other way its
    // tab goes, its program ends).
    static std::string kept_id(const TermView& v);
    static void kept_belongs(TermView& v, const std::string& root, u64 idle_s);
    static void stay(TermView& v);
    static bool follow(const TermView& v);   // a follow-file tab's
    // Whether Esc is nothing to what is in it: its program has ended, a
    // file followed, or its shell waits at an empty prompt (its marks say
    // so) with nothing selected and no copy mode for Esc to end.
    static bool esc_spare(TermView& v);
    // (A follow-file tab's) the file.
    static const std::string& follow_path(const TermView& v);
    // Whether it runs something besides its shell, and what, in words (a
    // build's command; the program in the foreground of a shell here).
    static bool busy_with(const TermView& v, std::string* what);
    // The folder its shell is in now: as the shell said (OSC 7), else as the
    // system has its process (/proc's cwd, proc_pidinfo), else where it started.
    static std::string cwd_now(TermView& v);
    static std::string process_folder(i64 pid);  // the folder a process here is in, and what it runs, in words ("": not known)
    static std::string process_words(i64 pid);
    static i64 pid(const TermView& v);  // its program's process here, while it runs (0: there, ended)
    static std::string tty(const TermView& v);

    // What it is asked.
    void send(TermView& v, std::string_view bytes);  // bytes to its program, as typed (the view back at the screen)
    static void send_file(TermView& v, std::string_view bytes);  // a file to a serial port's device: what is typed meanwhile goes before the rest of it
    static bool send_lines(TermView& v, const std::string& name, std::string_view text, const LineWait& wait);  // a text file (called `name`) a line at a time, each ended as Return is (false: one is being sent)
    static size_t file_stop(TermView& v);                        // the rest of it not sent: how many bytes
    void stop(TermView& v, bool hard);               // its program ended (hard: killed), its tab and text kept
    static void let_go(TermView& v);                 // its program here, which only held the terminal, no longer needed: ended, and said to be done
    void python_code(TermView& v, const std::string& code);  // code to the console, as a paste, and run (kept until it can take one)
    // Text pasted, as Cmd+V pastes it (bracketed when the program asked for
    // it), and Return after it if `run` (a line sent from a file's tab).
    void paste_text(TermView& v, const std::string& text, bool run = false);
    void paste(TermView& v, const std::string& text);  // (asked about first where a shell would run each line as it comes)

    // Copy mode: Vim's Normal mode over the lines the terminal keeps
    // (Ctrl+\ Ctrl+N); left with i, a, q or Esc.
    void vi_enter(TermView& v);
    static void vi_leave(TermView& v);
    // Typing broadcast: what is typed into one that has it on goes to every other that has it on.
    static void set_broadcast(TermView& v, bool on);
    static bool broadcasting(const TermView& v);

    // What it has to say since it was last asked: a monitor's news, its
    // name, the problems and crashes a command's output showed, the test
    // results and how it came out, how far it has got, and its end.
    struct News {
        bool monitor = false;  // (a serial port's or a board's stream's: news, title and crashes)
        bool output = false;   // what is on its screen may have changed (its programs wrote, it was resized): drawn again if it is on show
        std::vector<std::pair<std::string, int>> notices;
        std::vector<std::string> matches;  // (its lines that matched a pattern it watches for)
        std::string title;  // what to name its tab ("": as it is)
        bool found_new = false;
        std::vector<BuildProblem> found;
        std::vector<std::string> cores;  // core dumps a board wrote into it (CrashScan::cores)
        std::vector<FlashDumpSaid> flash_dumps;  // what a board said there of a dump kept in its flash (CrashScan::flash_dumps)
        std::vector<BuildScan::TestResult> results;
        std::optional<BuildScan::Outcome> outcome;
        std::optional<BuildScan::Progress> progress;
        std::optional<BuildSteps> steps;  // how far the build has got by its own count (Ninja's [n/m]: ninjaprogress.hpp)
        bool ended = false;  // (it has ended: said once, on the first sync after)
        int status = 0;      // (how: its exit code; -1 its connection went)
        bool lost = false, unstarted = false;
        std::string missing;  // (a command whose program the shell could not find: which, on which machine)
        bool follow = false;  // (a follow-file tab's: problems and crashes found, and its end)
        std::vector<std::pair<std::string, std::string>> notes;  // notifications its programs asked for (OSC 9, 777): title, text
        bool bell = false;  // it has rung its bell
        struct Done {  // a command of its shell that has ended (the last, of several)
            std::string line;
            int exit = -1;
            u64 took_ns = 0;
        };
        std::optional<Done> done;
        bool clipboard = false;  // its program put text on the clipboard (OSC 52): done
        std::vector<PrintedPort> printed;  // (on another machine) ports its programs printed they listen on (forward.hpp)
        bool sanitizer = false;  // a shell's: a sanitizer's report has begun in what it printed
    };
    News sync(TermView& v);
    // Whether a bell is to be said: the first since it was last looked at (seen).
    static bool bell_new(TermView& v);
    static void seen(TermView& v);
    // Its end written on its screen: a command's (status: as the build takes it), or a shell's that did not exit well.
    void say_ended(TermView& v, int status, const std::string& missing);

    // The views on show, each where its tab is (focused: the keyboard on
    // it), drawn.
    struct Placed {
        TermView* view;
        int x, y, w, h;
        bool focused;
        Font* font = nullptr;  // the size its split is zoomed to (its cells' size); null: the window's
    };
    void layout(std::span<const Placed> on_show, FrameDesc& fd);
    // When a frame is due next by itself (now_ns()'s time; 0: none): a
    // terminal whose screen was held mid-change (synchronized output) as laid out.
    u64 held_until() const { return held_until_ns_; }
    // When the guesses shown (predictive echo) go if no echo has come (0: none shown), as laid out.
    u64 guesses_until() const { return guesses_until_ns_; }
    // The cell under a point (line counted from the oldest in the history), as last laid out.
    static bool hit(TermView& v, int px, int py, int cw, int ch, u64* line, u32* col);
    // Where its cursor is, in pixels (its cell's top left), as last laid out: false where it is not on show.
    static bool cursor_px(TermView& v, int cw, int ch, int* x, int* y);

    enum class Key {
        kNotMine,
        kTook,     // taken (sent to its program, or copied)
        kChanged,  // taken, and what is on show changed
        kTookKey,  // taken, and the key's text is not typed after it
    };
    // (command: a command's keys, sent by the command search: copying and
    // the rest are the terminal's, and no key is the program's.)
    Key key(TermView& v, const SDL_KeyboardEvent& k, bool command);
    bool text(TermView& v, const char* text);  // (whether what is on show changed)
    void key_up(TermView& v, const SDL_KeyboardEvent& k);  // a key let go of: told if its press was, to a program that asked
    // A key as each terminal's program asked for keys: false if it is not told of it.
    static bool send_key(TermView& v, const TermKey& k);
    // A chord that is kept for the editor and that no command has
    // (Ctrl+Shift+I): the program's, if it asked for keys told apart.
    bool spare_key(TermView& v, const SDL_KeyboardEvent& k);
    void mouse_down(TermView& v, const SDL_MouseButtonEvent& b, int px, int py, SDL_Keymod mod);
    // The mouse moved (left: its left button held): to a program that asked
    // to be told, or what is chosen. Whether one of `on_show` took it (and
    // `changed`: what is on show changed).
    bool mouse_motion(std::span<TermView* const> on_show, int px, int py, bool left, SDL_Keymod mod, bool* changed);
    void mouse_up(std::span<TermView* const> on_show, int px, int py, SDL_Keymod mod);
    bool wheel(TermView& v, float y, int px, int py, SDL_Keymod mod);  // (whether what is on show changed)

    // Its lines as text, taken again if they have changed since `out` was;
    // its view scrolled to show one of them (~0: back to the screen).
    // `most`: only the last of them, about that many cells (out->first: the
    // first of those), for one that asks at every frame.
    static bool lines(TermView& v, TermLines* out, size_t most = ~size_t{0});
    static void view_line(TermView& v, u64 line, bool near_top = false);  // (near_top: a few rows under the view's top, not in its middle)
    // The time bus's (timebus.hpp), for a monitor's tab: the line chosen
    // (copy mode's cursor, else the first line selected; counted from the
    // first the terminal ever had), false if none; and a line marked as the
    // shared cursor's (copy mode's cursor put there, else the line selected),
    // in view.
    static bool time_cursor_line(TermView& v, u64* line);
    static void time_mark_line(TermView& v, u64 line);

    // The commands its shell marked (OSC 133): the view to the prompt before
    // the one at its top (by -1) or the one after (by 1, back to the screen
    // after the last); what the command gone to last (else the last that
    // ended) printed, selected. False (and the reason) when there is
    // nothing to go to.
    static bool prompt_step(TermView& v, int by, std::string* why);
    static bool select_output(TermView& v, std::string* why);
    // Those commands as blocks (termblocks.hpp). The one asked about: in
    // copy mode the one the cursor is in, else the one gone to last, else
    // the last that printed. Its output folded (or shown again); every
    // output of more lines than `over` (0: than the screen has) folded, and
    // how many; all shown again (false: none was folded). What is folded is
    // out of the view alone: selecting, copying, searching and the lines as
    // text have it all, and going to a line in it opens it.
    static bool fold(TermView& v, std::string* why);
    static u64 fold_long(TermView& v, u64 over);
    static bool unfold_all(TermView& v);
    // That command as it is now; the last run of a line (but not command
    // `not_id`) that printed and has ended.
    static bool block(TermView& v, TermBlock* out, std::string* why);
    static bool block_like(TermView& v, const std::string& line, u64 not_id, TermBlock* out);
    // A command's output filtered to its lines with `typed` in them
    // (TermFilter::make; "": shown whole again).
    static bool filter(TermView& v, u64 id, const std::string& typed, std::string* why);

    // (The tests.)
    std::string dump(TermView& v);
    static std::string dim_dump(TermView& v);
    // Its rows as last drawn (the tests'): ASCII, # for anything else (a
    // secret's dots), each row's trailing spaces gone, joined by "|".
    static std::string drawn_dump(TermView& v);
    static bool guessing(const TermView& v);  // predictive echo: characters shown before their echo
    static std::string predict_dump(TermView& v);  // what is shown before its echo, and the last echo's time
    // Its commands as marked: each "prompt ROW", then "> ROW" (its output), "= CODE" (its end), rows from the screen's top (less than 0: in the history); and the links on the screen's text.
    static std::string marks_dump(TermView& v);
    // What is said at the right of each prompt in the view: folds, filters, "timed" for a time (it differs from run to run).
    std::string blocks_dump(TermView& v);
    static bool shows(TermView& v, const std::string& text);      // the screen has this text
    static bool last_row_is(TermView& v, const std::string& text);  // the last row with anything on it is this, trimmed
    // Where this text first shows, its first letter's middle in the window
    // (the view scrolled to it, if it is in the history).
    bool text_at(TermView& v, const std::string& text, float* x, float* y);
    static std::string state_json(TermView& v);

private:
    Host& host_;
    Renderer& gpu_;
    u64 held_until_ns_ = 0;
    u64 guesses_until_ns_ = 0;
    void copy(TermView& v);
    std::string selected_text(TermView& v);
    void type(TermView& v, std::string_view bytes);  // as typed: and to the others, while it broadcasts
    bool type_key(TermView& v, const TermKey& k);
    bool guess(TermView& v, const char* text);  // predictive echo: what is typed guessed where it will show
    Key vi_key(TermView& v, const SDL_KeyboardEvent& k);
    void vi_text(TermView& v, const char* text);
    void vi_yank(TermView& v, u64 lines = 1);
    bool go_place(TermView& v, u64 line, u32 col);
    void flush_python(TermView& v, bool now = false);
    void folds_ended(TermView& v);
    static std::string missing_of(TermView& v);
    void lit_rows(TermView& v, u32 rows, u32 cols, std::vector<TermLit>* out);
    static bool tag_click(TermView& v, int px, int py, int cw, int ch);
};

}  // namespace blit

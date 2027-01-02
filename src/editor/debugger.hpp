#pragma once
// Debugging (debugger.cpp; dap.hpp talks to the debugger): breakpoints in
// the gutter, which move with their lines as the file is edited; sessions
// (lldb-dap, gdb, debugpy; here, on another machine, on a board through its
// debug preset); the Debug tab; the line it stopped on and the values in
// the text; the fault report, the disassembly, memory and the debug
// console, each in a tab of its own. This is the debugger's state and its
// logic; the app around it (appdebug.cpp) has the tabs, the splits, the
// editor and the frame, and is the Host: what the debugger asks of the rest
// of blit. What its debuggers say wakes the main loop as Wake::kDebug.
#include <SDL3/SDL_events.h>

#include <functional>
#include <stop_token>
#include <map>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "askanswer.hpp"
#include "build.hpp"
#include "common.hpp"
#include "debugtext.hpp"
#include "hungstacks.hpp"
#include "look.hpp"

namespace blit {

enum class LiveFor : u8;  // (livewatch.hpp)
class Editor;
class Syntax;
struct BoardDebug;
struct BoardStreams;
struct DumpImage;
class DeviceDesk;  // (devicedesk.hpp)
struct DeviceClaim;
struct DeviceLeft;
struct ScriptDebugger;
struct GpuLanesJob;  // (debugger.cpp)
struct GridSpec;
struct TextBox;
struct VecRegs;     // (vecregs.hpp)
struct RankValue;   // (mpivalues.hpp)
struct WrittenFile;  // (coredumps.hpp)
class LogBook;      // (logpoints.hpp)
class LockRecord;   // (lockorder.hpp)
namespace json {
class Value;
}

struct DebugVar {  // a member of a reference, as the debugger gives it (debug_variables)
    std::string name, value, type;
    i64 ref = 0, named = 0;
    u64 addr = 0;
    bool unreadable = false;  // the debugger could not read it: `value` says why
    i64 indexed = 0;          // how many elements it has (an array's: DAP's indexedVariables)
    // A row of `ref`'s elements, not a member: [chunk, chunk + chunk_count),
    // read when it is opened (an array's of more than a hundred).
    i64 chunk = -1, chunk_count = 0;
    std::string expr = {};  // how to name it in an expression, where the debugger says (DAP's evaluateName)
};

struct DebugProbeNote {
    u64 line;
    u32 col;
    std::string text;
};

class Debugger {
public:
    // The document in front, as the debugger asks of it.
    struct Front {
        u64 doc = 0;
        Editor* ed = nullptr;
        bool file = false;  // (a file's text: not a terminal's, nor a profile's)
        bool loading = false;
    };
    // A view of the window, for the line it stopped on and the values: its
    // document's text and syntax, and its grid.
    struct View {
        u64 doc = 0;
        Editor* ed = nullptr;
        const Syntax* syntax = nullptr;
        GridSpec* grid = nullptr;
    };
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual void redraw() = 0;
        virtual bool modal() = 0;          // (Vim's keys)
        virtual bool vim_normal_idle() = 0;  // (in Normal mode, nothing half typed)
        virtual bool inline_values() = 0;  // (debug.inline_values)
        virtual bool registers() = 0;      // (debug.registers)
        virtual void notify(const std::string& text, int level = 0) = 0;
        // Whether a board may be flashed or attached to now: false when a
        // script asked and hardware is not armed for scripts (said so).
        virtual bool hardware_armed(const std::string& what) = 0;
        // Who has each probe (devicedesk.hpp): a board session takes its own.
        virtual DeviceDesk& devices() = 0;
        // The find box: text typed (or a file's path, or a folder's), one of several chosen,
        // and what is typed in it now.
        enum Ask : u8 { kText, kFile, kFolder, kNewFile };  // (kFile: one there; kNewFile: where to write, there or not)
        virtual void ask(Ask what, const std::string& prompt, const std::string& typed, AskTake answer) = 0;
        // A file written under a name that was typed, asked about where it is
        // taken, and kept to be undone (`what`: what it is). False, and why
        // ("": the user said no).
        virtual bool write_file(const std::string& path, const std::string& what, std::string bytes, std::string* why) = 0;
        virtual AskRefuse ask_again() = 0;  // (Status::ask_again: why the answer being given will not do)
        virtual void choose_item(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chose) = 0;
        virtual void find_on_tab(std::function<void(const std::string&)> tab) = 0;
        virtual std::string find_typed() = 0;
        virtual void find_set_typed(const std::string& text) = 0;
        virtual std::string chord_text(SDL_Keycode key, SDL_Keymod mod) = 0;
        virtual std::string command_chord(std::string_view title) = 0;  // (the key a command has now, blit.keys' or blit's own; "": none)
        // Folders: the one worked in ("": none), the build's, the default one.
        virtual std::string folder() = 0;
        virtual std::string build_root() = 0;
        virtual std::string default_workdir() = 0;
        // The side panel.
        virtual int panel_px() = 0;
        virtual int panel_tab() = 0;
        virtual bool panel_has_keyboard() = 0;
        virtual void panel_toggle() = 0;
        virtual void panel_show_debug() = 0;
        virtual void panel_focus(bool on) = 0;
        // The documents: the one in front, any by its id, each open one.
        virtual Front front() = 0;
        // The expression chosen in the code in front, else the name at its
        // cursor: what a question for one starts with ("" for none).
        virtual std::string expr_at_cursor() { return {}; }
        virtual Editor* editor_of(u64 doc) = 0;
        virtual void each_doc(const std::function<void(u64, Editor&)>& fn) = 0;
        virtual bool open_path(const std::string& path) = 0;
        virtual void show_value_table(const std::string& expr) = 0;  // (a paused Python program's value as a table: App::value_table)
        virtual void scroll_to_cursor() = 0;  // (the document in front)
        // Its tabs: brought to the front (made, the first time: `id` set),
        // their text put in, the width of the split showing one (0: none on
        // show), the console's line typed on put in; the source of a frame
        // shown (in the split the keyboard came from, if it is in the
        // terminals' split); a terminal for the program; the debug console.
        virtual void tab(u64& id, const char* title, bool no_numbers) = 0;
        virtual void tab_fill(u64 doc, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col, bool errors) = 0;
        virtual void tab_lanes(u64 doc, u64 line, int current) = 0;  // which of its lines has a GPU wave's lanes as cells (~0: none), and the current lane
        virtual u32 tab_width(u64 doc) = 0;
        virtual void console_line(u64 doc, u64 start, const std::string& input, size_t at) = 0;
        // A file at a line (from 0), in front (beside: from the terminals'
        // split, in the split the keyboard came from, the keyboard staying
        // there); one still being read goes there once read, if `when_read`.
        virtual void open_at(const std::string& path, u64 line, bool beside, bool when_read) = 0;
        virtual u64 terminal(const std::string& dir, const std::string& command, const std::string& title) = 0;
        // Said once that terminal's program has ended: its exit status (-1: its connection went).
        virtual void terminal_ended(u64 doc, std::function<void(int status)> fn) = 0;
        // A notification with a button (what it is labelled, what it does).
        virtual void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> fn) = 0;
        virtual void console(bool toggle) = 0;
        virtual i64 term_pid(u64 doc) = 0;
        virtual std::string term_tty(u64 doc) = 0;
        virtual void term_let_go(u64 doc) = 0;  // that terminal's program, which only held it, is done
        // The build, the board, Python.
        virtual const BuildTask* run_config() = 0;
        virtual void run_config_take() {}  // (given again, where it names the file in front: debug_take)
        virtual bool run_config_trusted() = 0;  // (another tool's: only in a trusted folder; asked)
        virtual std::string build_program() { return {}; }  // (the program the folder's build made)
        virtual std::string build_program_seen() { return build_program(); }  // (the same for what is drawn: never waited for)
        virtual std::vector<std::string> build_programs() { return {}; }  // (every program the build makes that is there: CMake's executables)
        virtual const BuildTask* board_config() = 0;
        virtual std::string boards_root() = 0;  // the folder on the machine the boards are plugged into (BuildAccess has it)
        virtual void build_first(const std::string& what, std::function<void()> go, const BuildTask* config = nullptr, std::function<void(const std::string& why)> no = {}) = 0;
        virtual bool build_first_busy() = 0;
        virtual void build_first_settle() = 0;
        virtual bool build_ready_for(const std::string& root) = 0;
        virtual void build_when_ready(std::function<void()> go) = 0;
        virtual void flash_board(std::function<void(bool)> then, bool under_reset) = 0;
        virtual bool flash_busy() = 0;
        virtual void flash_forget() = 0;  // (the chip written by gdb's load: what blit flashed last is not known to be there)
        virtual void probe_choose() = 0;
        virtual void probe_match(const Board& board, std::function<void(const Board*)> go) = 0;  // (null: none for it)
        virtual std::function<std::vector<std::string>()> dump_elfs() { return [] { return std::vector<std::string>{}; }; }  // (the ELFs a board's dump may be of, likeliest first: asked on a worker)
        virtual BoardStreams rtt_streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool read_now) = 0;
        virtual void rtt_session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan) = 0;
        virtual bool rtt_session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, u64 ask, std::function<void()> go) = 0;
        virtual std::string py_adapter(const std::string& dir, std::string* python) = 0;
        virtual bool py_debug_ready(const std::string& dir, std::function<void()> then) = 0;
        virtual std::string py_debugpy_why(const std::string& remote) = 0;
        virtual std::string python_exe(const std::string& root) = 0;  // (the project's interpreter, but for uv's: "")
        virtual std::vector<std::string> pytest_args() { return {}; }  // (python.pytest_args, as words)
        virtual std::string python_named(const std::string& python, const std::string& root) = 0;
        virtual bool ran_there(const std::string& dir) = 0;
        virtual bool run_config_choose(const std::string&) { return false; }  // (debug.chain's next)
        virtual bool sim_debug() { return false; }  // (F5 on an HDL file, nothing else chosen: its project's simulation debugged; false: it says none)
        virtual bool cell_debug() { return false; }  // (F5 in a notebook's or a note's Python cell, nothing else chosen: that cell debugged; false: there is none)
        virtual bool scripts_debug() { return false; }  // (F5 on one of blit's own Lua scripts, nothing else chosen: the scripts debugged; false: it is none)
        virtual void board_stopped(bool) {}  // (a board's session has stopped, its frames known (true), or ended: the Kernel tab read again)
        // A frame's source that is not here (built in a container, on CI,
        // on another machine): as the paths map has it (paths.map, and those
        // chosen; pathmap.hpp), "" if it does not; every prefix so mapped
        // (whole folders), for the debugger to be told; one chosen, kept.
        virtual std::string source_mapped(const std::string&) { return {}; }
        virtual std::vector<std::pair<std::string, std::string>> source_maps() { return {}; }
        virtual void source_chosen(const std::string&, const std::string&) {}
        virtual bool debuginfod() { return true; }
        // ("NAME=value": the tokens a command line names a tool of, wokwi-cli's, from the keychain: tokens.hpp)
        virtual std::vector<std::string> tokens(const std::string&) { return {}; }  // (debug.debuginfod: gdb fetches missing debug info from DEBUGINFOD_URLS's servers)
        virtual void plot_show(const std::string&) {}     // (a VCD the live watch's scope writes: a wave tab following it)
        virtual void unnotify_starting(const std::string&) {}  // (the messages on show that start so, taken down)
        // Work off the main thread (a process list, py-spy's dump, rr ps):
        // what it gives back is run on the main thread when it is done.
        // (By default, here and now: a host with no workers.)
        virtual void background(std::function<std::function<void()>(std::stop_token)> job) {
            if (std::function<void()> then = job(std::stop_token())) then();
        }
        virtual void plot_changed(const std::string&) {}  // (written to since: the wave tab told)
        virtual void clip_set(const std::string& text) = 0;  // (copied: a value, a call stack)
        virtual std::string clip_get() = 0;                  // (pasted on its console's line)
        // Work on a worker (a command that may take a while: the main
        // thread waits on none); what it gives back run on the main thread.
        virtual void job(std::function<std::function<void()>(std::stop_token)> work) {
            if (std::function<void()> then = work({})) then();
        }
    };

    Debugger(Host& host, u64& gen);
    ~Debugger();
    Debugger(const Debugger&) = delete;
    Debugger& operator=(const Debugger&) = delete;

    bool debug_running() const;
    const std::string& debug_on_host() const;  // the machine its program is on, as paths there start ("ssh://box"; "" this one)
    bool debug_stopped() const;  // (stopped at a breakpoint, a step's end, a fault)
    u64 debug_stops() const;     // (how many times it has stopped: one stop told from the next)
    std::string debug_gpu_focus() const;  // ("wave (3,0,0)/1 lane 5" while stopped in a GPU wave; "" otherwise)
    void debug_target(std::string* program, std::string* args, std::string* cwd) const;  // (the Debug tab's program, its arguments and folder)
    void debug_toggle_break(i64 line = -1);  // (-1: the cursor's)
    void debug_edit_break(int part = 0);  // (0: its condition, hit count and log message in turn; 1: its condition alone; 2: its log message alone)
    void debug_breaks_every(bool remove);  // every breakpoint removed, or disabled (all disabled: enabled)
    void debug_send_breaks(const std::string& path);
    bool debug_chosen_break(i64 at, std::string* path, u32* line);
    void debug_enable_break(i64 line = -1);  // (-1: the cursor's, or the Debug tab's chosen)
    bool debug_temp_break(u32 line);  // a breakpoint of blit's own on a line (from 0) of the file in front (false: one is there already)
    void debug_temp_clear();          // and those taken away
    void debug_temp_drop(const std::string& path, u32 line);  // one of them taken away (a line from 0, where it is now)
    std::vector<u32> debug_temp_lines(const std::string& path) const;
    bool debug_stop_place(std::string* path, u32* line) const;  // where it stopped: the top frame's file and line (from 1)
    void debug_breaks_said(const std::string& path, const std::vector<u32>& asked, bool ok, const json::Value& answers, const std::string& message);
    void debug_breaks_moved(const std::string& path, const std::vector<std::pair<u32, u32>>& moves);
    void debug_break_event(const json::Value& body);
    u32 debug_gutter(u64 doc, Editor& ed, u64 line);
    std::string debug_session_text() const;  // (the breakpoints and watches, in the folder's session)
    std::vector<std::string> debug_breaks_set() const;  // (those that are on, "/whole/path/app.c:42", and the functions')
    void debug_session_take(const std::vector<std::string>& lines);
    std::vector<u64> debug_break_lines(u64 doc, const Editor& ed);  // (the file's breakpoints' lines, from 0: the scroll bar's marks)
    void debug_start();
    void debug_matlab(const BuildTask& rc);  // (a MATLAB run configuration: MATLAB's debugger, through blit --matlab-dap)
    // A simulation line by line, through blit --sim-dap (simdap.cpp), given `arguments`; `stopped` before each stop.
    void debug_sim(const std::string& root, const std::string& arguments, std::function<void(u64, const std::string&, bool)> stopped);
    bool debug_simulation() const;
    // blit's own scripts debugged, in this process (luadebug.hpp): `serve`
    // takes the requests, `begun` is given what takes the answers. Beside
    // what is debugged already. Whether they are.
    void debug_scripts(std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun);
    bool debugging_scripts() const;
    // A notebook's cell debugged in its kernel (celldebug.hpp), `name` as
    // the Debug tab has it; `again`: what restarting it does.
    void debug_cell(const std::string& name, std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun, std::function<void()> again);
    void debug_scripts_loading();  // a file of theirs is about to be run: their breakpoints said again, for its text as it is now
    // A session's start (appdebug.cpp): the debugger started, then told to
    // launch, to attach to a process, or to open a core file.
    bool debug_open(const std::string& near, const std::string& dir, bool python, const std::string& adapter = {});
    void debug_pytest(const std::string& root, const std::string& id, const std::vector<std::string>& more = {}, const std::vector<std::string>& env = {}, const std::string& module = "pytest");  // (a pytest test, under debugpy; more words for pytest, NAME=value; what runs it: pytest, or blit's module for unittest's)
    void debug_begin(const std::string& request, const std::string& arguments);
    void debug_send_after();
    void debug_send_source_map(const std::string& from, const std::string& to);  // (gdb's substitute-path, lldb's target.source-map)
    void debug_map_frames();
    void debug_ask_source(const std::string& printed);  // the frames' sources that are not here, as mapped; one that is not, asked about once
    void choose_program(const std::string& start, std::function<void(const std::string&)> then);  // (the build's programs first, then any file)
    void debug_launch();   // (F5's, once what it builds first has been built)
    const BuildTask* debug_board_config();  // the run configuration F5 debugs as a board, through its preset
    void debug_board(bool attach, bool under_reset = false);          // F5 on a board (built, flashed, reset, run to main), or the running board attached to
    void debug_board_under_reset();         // "Debug the board, connecting under reset": F5's, its probe connecting with the chip held in reset
    bool debug_board_plan(bool attach, BuildTask* c, std::string* elf, BoardDebug* plan, bool under_reset = false, bool whole = false);
    // (Of `c`, whichever is chosen now. `whole`: its ELF read now if it was
    // not yet: the tests'.)
    void debug_board_plan_of(bool attach, BuildTask* c, std::string* elf, BoardDebug* plan, bool whole = false);
    void debug_board_look(BuildTask c, std::function<void(const BuildTask&)> go);
    std::string debug_board_dump(bool attach);  // (the tests: what its preset starts)
    // How a board's session begins: attached to as it is, or reset and run
    // to main; and one ended for a flash or a Board action, begun again
    // (going on, if it was).
    struct BoardStart {
        bool attach = false;
        bool again = false;
        bool go_on = false;
        u64 ask = 0;  // (debug_board_begin's: which session asked for, State::board_ask)
        std::string replay = {};  // (a QEMU recording's folder: it steps back)
    };
    void debug_board_begin(const BuildTask& c, const BoardDebug& plan, const std::string& elf, BoardStart start);
    void debug_board_open(const BuildTask& c, const BoardDebug& plan, const std::string& elf, BoardStart start);
    // The probes its board sessions hold (one still letting go of its own
    // too); one ended for whoever needs its probe, `gone` called once that
    // is free; and begun again, the board left so.
    std::vector<DeviceClaim> debug_board_claims() const;
    void debug_board_let_go(const DeviceClaim& c, std::function<void(std::string why)> gone);
    void debug_board_take_back(const DeviceClaim& c, const DeviceLeft& left);
    std::string debug_board_name() const;  // the run configuration a board session under way debugs ("" none)
    bool debug_board_stopped(const json::Value& body);  // a board's stop: passed over on the way to main (true)
    // Python and native together (debug_mixed_start): the native side's own
    // stops passed over (true), the other side's stack asked for at a stop,
    // py-spy's dump taken in.
    bool debug_mix_stopped(const json::Value& body);
    void debug_mix_ask();
    void debug_mix_sync();
    void debug_mix_snap();
    // The signals tab, read and filled; what was changed in it given to a
    // session as it starts; a sanitizer's report functions as breakpoints.
    void debug_signals_read();
    void debug_signals_fill();
    void debug_signals_apply();
    bool debug_sanitized();
    void debug_sanitized_look();  // (whether it is, read on a worker as a session starts: debug_sanitized waits only for what is left)
    // A shell command (fs_run's: a login shell, on the folder's machine) run
    // on a worker; then, on the main thread, whether it succeeded and what
    // it printed.
    void debug_shell(const std::string& dir, std::string cmd, int ms, std::function<void(bool, const std::string&)> then);
    // A board's stop at a fault (fault.hpp): read, named, reported.
    // (DebugVar: before the class, so that app.hpp can name it without this header.)
    // `ref`'s members; an array's (`indexed` elements) more than a hundred
    // given as rows of them (DebugVar::chunk), each read when opened by
    // asking for that range (start, count).
    void debug_variables(i64 ref, i64 named, std::function<void(std::vector<DebugVar>)> then, i64 indexed = 0, i64 start = -1, i64 count = 0);
    void debug_registers(i64 frame, std::function<void(std::map<std::string, u64, std::less<>>)> then);
    void debug_read_words(u64 addr, u32 count, std::function<void(std::vector<i64>)> then);
    void debug_fault_look();
    void debug_fault_cm(u64 gen);
    void debug_fault_done(u64 gen);
    void debug_fault_names(const std::vector<u64>& addrs);
    void debug_fault_task(u64 gen, size_t i);  // (the RTOS task that was running, by its kernel's current-task pointer)
    void debug_fault_take();
    void debug_fault_open();  // "Show the fault report"
    // A board's peripherals (its SVD): their tab, a register's hover.
    const struct Svd* debug_svd();
    // (With no session too: a run configuration's board, null for none.)
    std::shared_ptr<const struct Svd> debug_config_svd(const std::string& root, const struct Board* board, std::string* why);
    void debug_packs_changed();  // (a chip's pack fetched: a board's session that had none of its chip's has it)
    u64 debug_packs_gen() const;
    void debug_periph_open();  // "Show the peripherals"
    void debug_periph_fill(i64 at);
    void debug_periph_read(const struct SvdPeripheral& p);
    void debug_periph_read_one(const struct SvdRegister& r, std::function<void()> then);
    void debug_periph_refill();
    void debug_periph_write(const struct SvdPeripheral& p, const struct SvdRegister& r, const struct SvdField* f);
    void debug_periph_stopped();
    bool debug_periph_key(const SDL_KeyboardEvent& k);
    bool debug_periph_hover(const std::string& periph, const std::string& reg, std::function<void(std::vector<std::string>)> then);
    bool debug_hover_value(const std::string& expr, std::function<void(std::string, std::string)> then);  // (a name's value under the mouse, while stopped)
    bool debug_inspect_value(const std::string& expr, std::function<void(bool, std::string, std::string)> then);  // (the Inspector's: told whether it could be)
    std::string debug_periph_dump();  // (the tests: the tab's lines)
    // Live watch (livewatch.hpp): expressions read while the board runs, in a tab of their own.
    void debug_live_open();                   // "Show the live watch"
    void debug_live_add(const std::string& typed = {});  // "Watch live..."
    void debug_live_add_many(const std::vector<std::string>& exprs);  // (each not watched yet, the tab opened)
    void debug_live_fill(i64 at);
    void debug_live_refill();
    void debug_live_resolve();               // (at a stop: the expressions' addresses, sizes and types)
    void debug_live_take();                  // (the poller's reads taken in)
    void debug_live_forget();                // (a stop: why they failed before it)
    void debug_live_start(const BoardStreams& s);
    void debug_live_spans();
    void debug_live_sampled(const std::vector<std::pair<u64, std::map<u64, std::string>>>& samples);
    // The board's registers its sources name (appregs.cpp) and its units'
    // (appchip.cpp), read beside the live watch while it runs: exactly the
    // spans each wants; what was read last.
    void debug_regs_want(LiveFor who, const std::vector<struct LiveSpan>& spans);
    void debug_regs_on(LiveFor who, bool on);  // (whether they are to be: a session then opens the connection that reads them)
    const struct LiveRegs& debug_regs();
    void debug_live_job(struct LiveJob job);  // (one of its name in place of the last; with no `run`, taken away)
    std::shared_ptr<const struct Svd> debug_board_svd(std::string* why);
    bool debug_live_key(const SDL_KeyboardEvent& k);
    std::string debug_live_dump();  // (the tests: the tab's lines)
    // Probes (the live watch drawn in the source while the board runs).
    void debug_probe(const std::string& expr);  // "Probe this" (again: removed)
    void debug_probes_clear();
    void debug_probe_sample(u64 reads);
    std::string debug_probe_words(size_t i) const;
    void debug_probe_marks(std::span<const View> views);
    std::string debug_probe_dump();
    // The probes' notes in view vi as last drawn: each one's line, column and words ("â " first, as put).
    using ProbeNote = DebugProbeNote;
    std::vector<ProbeNote> debug_probe_notes(u32 vi) const;
    void debug_live_plot();            // "Plot the live watch" (or stop plotting it)
    void debug_live_trigger();         // "Set the live watch's trigger..."
    void debug_live_rearm();           // (a single capture's: armed again)
    std::string debug_live_scope_dump();  // (the tests: the plot's state)
    // A board's memory read while its session is stopped (the flash read back: appfwimage.cpp):
    // `then` given the bytes, and how many of them were read before one could not be.
    bool debug_board_stopped() const;
    // An expression that calls a function of `program`, evaluated at each of
    // its stops before its stack is asked for (a co-simulation's: its design
    // brought to the same moment, cosim.hpp), `then` given what it returned
    // ("": it could not be called).
    void debug_call_at_stops(std::string program, std::string expression, std::function<void(const std::string&)> then);
    std::string debug_fault_title() const;  // (the fault stopped at, in a few words; "" for none)
    void debug_read_bytes(u64 addr, u64 len, std::function<void(std::string bytes, u64 read)> then);
    // Memory written as it is, asked for at once: nothing asked for later comes before it (false: it could not be).
    void debug_write_bytes(u64 addr, const std::string& bytes, std::function<void(bool ok)> then);
    // A line to the debugger as its console takes it (gdb: one of its commands), while stopped: `then` given its output.
    void debug_repl(const std::string& line, std::function<void(bool ok, std::string out)> then, bool framed = true);  // (framed: in the frame shown)
    // The data views' (appdebugdata.cpp). The vector registers of the frame
    // chosen, or why not; the thread and function chosen while stopped, in
    // words ("main, worker 2"), and that thread and frame's number as a key.
    void debug_vector_registers(std::function<void(VecRegs, std::string why)> then);
    std::string debug_where() const;
    std::string debug_where_key() const;
    // What the logpoints have said, and that let go of.
    const LogBook& debug_logs() const;
    void debug_logs_clear();
    // The order threads take locks in: recorded or not (from the next stop,
    // where a program is running), and the record of the session in front, or
    // the last there was (null: none), with what is to be said of it.
    void debug_locks_record(bool on);
    bool debug_locks_recording() const;
    std::shared_ptr<const LockRecord> debug_locks(std::string* state) const;
    void debug_locks_begin();
    void debug_locks_end();
    void debug_fault_fill(bool fresh);
    void debug_fault_relayout();  // (the report's tab, for its split's width now)
    bool debug_fault_key(const SDL_KeyboardEvent& k);  // Enter on the report's stacked PC: its source and instructions
    void debug_fault_goto(u64 addr);
    std::string debug_fault_dump(bool report);  // (the tests: the Debug tab's line, or the report's lines)
    bool debug_fault_line(const std::string& name);  // (the tests: the report's cursor on a register's line)
    std::string debug_disasm_dump();  // (the tests: the disassembly tab's line at its cursor)
    void debug_restart();  // the session ended and started again as it was (built again first, as F5 builds)
    std::string debug_in_terminal(const std::string& arguments);  // (the debugger's runInTerminal: a terminal tab running it; what blit answers)
    void debug_attach_pick();
    void debug_attach(i64 pid, const std::string& program = {}, const std::string& name = {});
    // Whether a session (the one in front, or one beside it) is attached to the process.
    bool debug_attached_to(i64 pid) const;
    // The signals the session in front lets pass to its program without
    // stopping or saying so (MATLAB's JVM's SIGSEGV and SIGBUS, which it
    // handles itself), as its signals table would.
    void debug_quiet_signals(const std::vector<std::string>& names);
    void debug_ranks();  // "Debug each MPI rank": a session attached to each rank of the run
    void debug_ranks_found(const std::string& root, bool ok, const std::string& out);  // (the processes listed, on a worker)
    // What `expr` is in each rank debugged (the sessions named for one; with
    // none, every session), read in the innermost frame of the function shown
    // in front, or in the frame a rank has chosen where it is not in that
    // function. The ranks given back, in order; those paused are asked, and
    // `got` given each one's answer with its place among them.
    std::vector<RankValue> debug_ask_ranks(const std::string& expr, const std::function<void(size_t, RankValue)>& got);
    std::string debug_ranks_key() const;  // (another, once one of them stops, goes on or ends)
    void debug_ranks_all(const std::string& what);  // each of them paused ("pause") or let go on ("continue")
    void debug_core_pick();
    void debug_pyspy_pick();  // "Show what this process is doing": a Python process's stacks, as py-spy dumps them
    void debug_pyspy(i64 pid);
    void debug_pyspy_listed(const std::string& ps);  // (the processes listed, on a worker: the Python ones to choose from)
    void debug_pyspy_dumped(i64 pid, const std::string& dir, bool ran, const std::string& out);  // (py-spy's dump, run on a worker)
    // Python's: debugpy listening (`--listen host:port`) connected to; a
    // process attached to; a child process's own session; the native
    // debugger attached to the Python session's process too.
    void debug_py_listen_pick();
    void debug_py_listen(const std::string& host, i64 port, int wait_s = 0);  // (wait_s: tried again until it listens, that long)
    void debug_cmake(const std::string& source, const std::string& build);  // CMake's configure run under its own debugger (3.27 and later)
    void debug_py_attach_pick();
    void debug_py_attach_listed(const std::string& ps);  // (the processes listed, on a worker)
    void debug_py_attach(i64 pid);
    void debug_py_child(const std::string& args);
    void debug_script_child(const ScriptDebugger& by, const std::string& args);
    void debug_native_too();
    // Python and native together: the Python program under debugpy and the
    // native debugger attached to its process, one call stack of the two
    // (the Python frames where the interpreter's frames run them, between
    // the C and C++ frames), the keys going to whichever side has stopped.
    void debug_mixed_start();
    void debug_mixed_arm();  // (the next Python session, a test's too, gets the native debugger beside it)
    std::string debug_mixed_dump();  // (the tests: that stack, inner first)
    // The debugger's signals (gdb's `info signals`, lldb's `process handle`)
    // in a tab: each stops the program, is said, is passed to it or not.
    void debug_signals_open();
    bool debug_signals_key(const SDL_KeyboardEvent& k);
    std::string debug_signals_dump();
    void debug_freeze_toggle();    // the other threads held while the one shown steps or goes on
    void debug_sanitizer_toggle(); // a stop at a sanitizer's report (ASan, UBSan, TSan), before the program goes on or dies
    void debug_core(const std::string& program, const std::string& core);  // (a program's core, or a board's dump: program "" for the one it is of)
    void debug_core_open(const std::string& program, const std::string& core, std::shared_ptr<const WrittenFile> written = {});
    void debug_core_kept(const std::string& dir, const std::string& exe, i64 pid);  // (one systemd keeps: written out, then debugged)
    void debug_core_look(const std::string& file, std::function<void(bool dump)> then);
    void debug_dump(const std::string& program, const std::string& file);
    void debug_dump_open(const std::string& program, const std::string& elf, const std::string& file, const std::string& here, std::shared_ptr<const DumpImage> dump);
    // A debug bundle's stop (stoprecord.hpp), its files in `folder`, shown as
    // a stop is, to read only: through blit --bundle-dap (bundledap.hpp).
    void debug_bundle(const std::string& folder, const std::string& name);
    // What a bundle needs of the session that it can't ask its debugger for.
    struct StopNow {
        std::string name, debugger;     // what is debugged, by which debugger
        std::string program;            // its file (a board's: its ELF), on this machine or another
        std::string reason, exception;  // why it stopped; the exception's or the fault's title
        std::vector<std::string> details;  // the exception's lines, the fault's report
        i64 thread = 0;
        bool bundle = false;            // (it is a bundle's own)
    };
    StopNow debug_stop_now() const;
    // A request of the debugger's own, answered on the main thread (at once,
    // with false, where there is no session).
    void debug_request(const std::string& command, const std::string& args, std::function<void(bool ok, const json::Value& body)> then);
    // The board's peripheral registers as read last, a line each ("": none
    // was): those opened in the Peripherals tab.
    std::string debug_periph_text() const;
    void debug_rr_record();  // "Record the program with rr" (Linux): in a terminal tab, into blit's cache
    void debug_rr_pick();    // "Replay an rr recording…": the cache's, the newest first
    void debug_rr_replay(const std::string& trace);
    void debug_rr_listed(const std::string& trace, const std::string& ps);  // (rr ps's list, read on a worker)
    void debug_qemu_replay(const std::string& dir);  // (a recording "Record the firmware under QEMU" made: its folder)
    void debug_reverse(const std::string& how);  // a replay's step back: "next", "step", "finish", "continue"
    // Questions asked of a recording (an rr replay, or gdb's own record from
    // a stop): where a value came from (its last write, and what that line
    // read, a hop at a time), and a logpoint's every hit over the whole run.
    void debug_record_toggle();  // "Record the run from here, to step back": gdb's record full
    void debug_origin(const std::string& expr);  // "Where did this value come from?"
    void debug_origin_stopped(const json::Value& body);
    void debug_origin_landed();
    void debug_sweep(const std::string& path, u32 line);  // "Run the logpoint over the whole recording"
    void debug_sweep_goto(u32 hit);                       // (from 1)
    void debug_sweep_at_cursor();
    bool debug_sweep_stopped(const json::Value& body);
    std::string debug_hits_csv();
    void debug_hits_open();  // "Open the logpoint's hits as a table"
    void debug_gdb(const std::string& line, std::function<void(bool, std::string)> then);
    void debug_gdb_python(const std::string& code, std::function<void(bool, std::string)> then);
    void debug_nan_toggle();            // "Stop at the first NaN (on or off)"
    void debug_send_fpe();
    void debug_send_functions();
    void debug_break_function();
    void debug_set_value(u32 var);
    void debug_watch_writes(u32 var, const std::string& access = "write");  // ("read", "readWrite": its reads, or both)
    void debug_watch_pick(u32 var);
    void debug_data_drop(size_t i);
    void debug_send_data();
    void debug_run_to_cursor();
    void debug_jump_to_cursor();
    bool debug_disasm_front() const;
    void debug_disasm_open();
    void debug_log_open();
    void debug_log_fill();
    void debug_waves_open();   // "Show the GPU's waves"
    void debug_waves_fill();
    bool debug_waves_key(const SDL_KeyboardEvent& k);  // Enter on a wave: it is the current thread; / filters
    void debug_gpu_ask(const std::vector<std::string>& lines, std::function<void(std::vector<std::string> said)> then);
    std::string debug_gpu_choose(int lane) const;
    void debug_lanes_ask();
    void debug_lanes_each(std::vector<int> lanes, std::vector<std::string> commands, std::function<bool()> wanted, std::function<void(size_t row, size_t command, bool ok, const std::string& out)> said,
                          std::function<void()> done);
    void debug_lanes_next(const std::shared_ptr<GpuLanesJob>& job, size_t row);
    void debug_vregs_open();  // "Show the GPU's vector registers"
    void debug_vregs_fill();
    void debug_lanevals_open();  // "Show a value in each GPU lane…"
    void debug_lanevals_fill();
    void debug_disp_open();   // "Show the GPU's dispatches"
    void debug_pause_overdue();
    void debug_pause_ask();
    void debug_request_overdue();  // (a request not answered after a while, while stopped: said, and asked about)
    void debug_toggle_gpu_errors();
    void debug_disasm_ask(bool from_ip = false);
    void debug_disasm_render(u64 at);
    void debug_disasm_custom();
    void debug_disasm_more(int dir);  // (more instructions before (dir < 0) or after those shown)
    void debug_send_instructions();
    void debug_memory_pick();
    void debug_memory_at(const std::string& expr, const std::string& name, const std::string& space = {});
    void debug_memory_open(u64 addr, const std::string& name, const std::string& space = {});
    void debug_memory_show(u64 addr, std::vector<i32> now, i64 line, i32 byte);
    void debug_memory_page(int by);
    void debug_memory_ask(i64 line, i32 byte);
    void debug_memory_read(i64 line, i32 byte);
    void debug_memory_gpu(u64 addr, u64 count, i64 line, i32 byte);
    void debug_memory_value(const std::string& expr, const std::string& name, const std::string& space, const AskRefuse& refuse);
    void debug_memory_write();
    void debug_memory_type();
    void debug_watch_open(u32 w, i32 k);
    void debug_memory_as(bool picture);
    void debug_memory_read_whole(u64 addr, struct MemShape shape, const std::string& name, bool picture);
    void debug_memory_units();  // bytes, or words of 2, 4 or 8 bytes
    void debug_memory_save();   // the memory shown, to a file
    void debug_disasm_at();     // "Show the disassembly at…"
    void debug_end();
    void debug_park();
    void debug_switch(size_t i);
    void debug_each_other(const std::function<void()>& fn);
    void debug_start_another();
    void debug_chain_next();  // (debug.chain: the front session parked, the next configuration's started)
    void debug_sync_session(bool* stopped);
    void debug_command(const std::string& what);
    void debug_frame(u32 i, bool show);
    void debug_stack();
    void debug_gpu_call_failed(u32 first);
    bool debug_stop_call();
    void debug_more_frames();  // more of the call stack, past the 64 frames read at a stop
    void debug_threads();
    void debug_refused(u64 stops, const std::string& what, const std::string& why);
    void debug_thread(u32 i);
    void debug_name_waves();
    void debug_watch_eval();
    void debug_watch_add(const std::string& expr);  // (an expression watched, not watched yet; the Debug tab shown)
    void debug_expand(u32 i);
    void debug_sync();
    void debug_evaluate(const std::string& start = {});
    // Paused under debugpy: the array `expr` is (in the frame chosen) saved
    // as a .npy, by an evaluate of numpy's save, and done(path) told where
    // (a path to open: another machine's with its prefix), or done("", why).
    void debug_picture(const std::string& expr, std::function<void(const std::string& path, const std::string& why)> done);
    // Python of blit's own that defines answer(names, ask), run where the
    // paused program is, given the names of the frame shown (Kernel::python's
    // sort): the text it gives, or why there is none. false: none is paused.
    bool debug_python(std::string_view code, std::string_view ask, std::function<void(bool ok, const std::string& text)> then);
    void debug_table(const std::string& expr, std::function<void(const std::string& path, const std::string& why)> done);
    // A tab's file shut: one of those two's, written for that tab alone, is removed.
    void debug_file_closed(const std::string& path);
    // A value and what is in it, read whole: its members, and what each
    // pointer points at, each place once (a pointer to one already read is
    // left closed: `points` says which). At most kValueNodes of them.
    using ValueNode = DebugValue;  // (debugtext.hpp)
    static constexpr u32 kValueNodes = 400;
    // `expr` in the frame chosen, read so; done(nullptr, why) if it cannot be.
    void debug_value_tree(const std::string& expr, std::function<void(std::shared_ptr<ValueNode>, const std::string& why)> done);
    void debug_var_table(u32 var);
    bool debug_python_paused() const;
    void debug_complete(const std::string& typed);
    void debug_panel_draw(struct TextBox& box, bool focused);
    void debug_do(u32 i);
    void debug_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool debug_panel_key(const SDL_KeyboardEvent& k);
    void debug_panel_wheel(float dy);  // (the mouse wheel over it)
    void debug_copy(char what);  // the Debug tab's row chosen copied: 'v' its value, 'n' name = value, 'e' it as an expression; on the stack, 's' it, 'a' every thread's
    void debug_set(const std::string& what, const std::string& value);
    std::string debug_dump();
    std::string debug_breaks_dump();
    std::string debug_inline_dump();  // (the notes after the lines of the first view, as last drawn)
    std::string debug_changed_dump();  // (the variables and watches changed since the stop before, and the values in the code drawn so)
    std::string debug_rows_dump(const std::string& from, u32 n);  // (the Debug tab's rows from a heading, as last drawn)
    std::string debug_rows_text() const;  // the Debug tab's rows as last drawn, a line each (threads, the stack, variables, watches)
    bool debug_pick(const std::string& section, u32 n, const std::string& name = {});
    // The exceptions the debugger stops at (its filters, chosen in the Debug
    // tab), what it says of the one it stopped at; and the debug console, a
    // tab in the terminals' split: what the debugger says, and its command line.
    void debug_send_exceptions();
    void debug_exception_info(i64 thread);
    void debug_signal_info(i64 thread);  // (gdb's: the signal its stop names none of, from $_siginfo)
    // Every thread of the program paused, its stack (64 frames), its system
    // id, and for one waiting in a mutex's lock that mutex and its holder's
    // LWP where they can be read (hungstacks.hpp); why not, if it cannot.
    void debug_all_threads(std::function<void(std::vector<HungThread>, const std::string& why)> done);
    void debug_cond_failed();
    bool debug_console_doc(u64 doc) const;
    bool debug_console_key(const SDL_KeyboardEvent& k);
    bool debug_console_text(const char* text);
    void debug_console_fill(bool to_input);
    void debug_console_line();
    void debug_console_send();
    void debug_console_complete();
    void debug_console_value(u64 id);
    // What Debug runs (a run configuration's: its program, arguments,
    // folder, environment and how), and that in words (the tests').
    void debug_take(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env, const BuildTask::Debug& how = {}, const std::string& from = {});
    // The same, for one session (a test's): what was chosen is put back as it ends.
    void debug_take_once(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env);
    std::string debug_target() const;
    // Its program and folder forgotten if they are in `was` and not in `now` (another folder opened).
    void debug_forget(const std::string& was, const std::string& now);
    // The line it stopped on and the values, in the views.
    void debug_marks(std::span<const View> views);
    // The debug console's tab: made by the app (its id given here), its text.
    u64 debug_console_tab() const;
    void debug_console_made(u64 doc, u64 back);
    void debug_console_typing();
    u64 debug_disasm_doc() const;  // the disassembly's tab (0: none)
    u64 debug_console_back() const;  // the split the keyboard came to the console from
    bool debug_board_ending() const;  // the last board session's debugger, and its gdb server, still going
    // `then` once that has let go of the probe (at once if it has): run
    // from debug_sync on a wake, the main thread never waiting for it.
    void debug_board_free(std::function<void()> then);
    void debug_board_freed();
    // (The tests: a board's build and flash under way, the session after
    // them; the session as `state` says ("answers", "stopped", else ended),
    // and what was asked of its debugger answered.)
    bool debug_board_waiting() const;
    bool debug_board_readying() const;  // (what its session needs is read or fetched on a worker)
    bool debug_settled(const std::string& state) const;
    bool debug_answered() const;

private:
    struct State;
    Host& host_;
    u64& gen_;
    std::shared_ptr<State> s_;
    bool catch_gpu_ = true;  // a failed HIP or CUDA call stops the program, in each session ("Stop when a HIP or CUDA call fails")
    bool nan_traps_ = false;  // "Stop at the first NaN": each native session's floating-point exceptions trapped, a Python one's NumPy made to raise
};

// A value's ink among an editor's or a popup's (the theme's palette, whose
// syntax inks are given out as the documents on show use them): its kind's
// syntax colour where the palette has it, an address quiet, the rest plain.
Ink value_ink_in_editor(const TabLooks& looks, std::string_view value);

}  // namespace blit

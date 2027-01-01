#pragma once
// DebugAccess: the debugger as a feature sees it: a program debugged (once,
// attached to, a core dump, a test, Python's debugpy, QEMU's recording), the
// board being debugged (stopped, its fault, its memory, its SVD, its
// debugger's console and the breakpoints of blit's own), whether it runs,
// source paths mapped, the Debug tab.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

namespace json {
class Value;
}

struct FileCoverage;
struct Svd;
struct LinkSpec;  // (linktab.hpp)
struct CrashOptions;  // (crashscan.hpp)
struct Doc;       // (doc.hpp)
struct LiveSpan;  // (livewatch.hpp)
struct LiveRegs;
struct LiveJob;
enum class LiveFor : u8;

class DebugAccess {
public:
    virtual ~DebugAccess() = default;

    // A program started in the debugger, once, the run configuration left
    // as it is.
    virtual void debug_once(const std::string& program, const std::string& args, const std::string& cwd) = 0;

    // The board being debugged: whether it is stopped, what stopped it (a
    // fault's name, "" for none), its memory read (`then` given the bytes
    // and where they were read from), a line given to its debugger (`then`
    // given whether it took it and what it said), its memory written before
    // anything asked for later (`then` given whether it could be), its SVD
    // (null: none).
    virtual bool board_stopped() = 0;
    virtual std::string fault_title() = 0;
    virtual void read_memory(u64 addr, u64 len, std::function<void(std::string, u64)> then) = 0;
    virtual void write_memory(u64 addr, const std::string& bytes, std::function<void(bool)> then) = 0;
    virtual void debugger_line(const std::string& line, std::function<void(bool, std::string)> then) = 0;
    virtual const Svd* svd() = 0;

    // Its registers while it runs: the spans `who` wants read beside the
    // debugger, exactly those (none: no more reading), and what was read last;
    // whether a session is to open the connection that reads them; its
    // SVD whether it runs or not (null, with why, where it has none).
    virtual void board_regs_want(LiveFor who, const std::vector<LiveSpan>& spans) = 0;
    virtual const LiveRegs& board_regs() = 0;
    virtual void board_regs_on(LiveFor who, bool on) = 0;
    // Something read through that connection while there is one, on its
    // thread (livewatch.hpp), in place of the last of its name; with no
    // `run`, no more.
    virtual void board_live_job(LiveJob job) = 0;
    virtual std::shared_ptr<const Svd> board_svd(std::string* why) = 0;
    // The SVD of the project's board with a session or without: the
    // session's, else that of the board's run configuration (board.svd, or
    // its chip's pack's); null, with why, where there is none.
    virtual std::shared_ptr<const Svd> project_svd(std::string* why) = 0;
    virtual void chip_packs_changed() = 0;  // (a pack has been fetched: a board debugged with no SVD of its chip has it)
    // The breakpoints that are on, by file and line ("/p/app.c:42") or function.
    virtual std::vector<std::string> breakpoints_on() = 0;

    // The lines the last run with coverage ran in a file (null: none).
    virtual const FileCoverage* coverage_of(const std::string& path) = 0;

    // Style 5 in a view's text drawn as a fault is (the problems' red).
    virtual void view_faults(u64 id) = 0;

    // Expressions added to the debugger's live watch.
    virtual void watch_live(const std::vector<std::string>& exprs) = 0;

    // Whether the debugger is running a program.
    virtual bool debug_running() = 0;

    // Whether the native debugger is attached to a process; it attached to one
    // (`name`: what the user is told it is), the signals named let through
    // without stopping.
    virtual bool debug_attached_to(i64 pid) = 0;
    virtual void debug_attach_quiet(i64 pid, const std::string& name, const std::vector<std::string>& quiet) = 0;

    // A recording QEMU made (its folder) replayed in the debugger.
    virtual void debug_qemu_replay(const std::string& dir) = 0;
    // And one of rr's.
    virtual void debug_rr_replay(const std::string& dir) = 0;

    // A test debugged: a pytest test (args: more words for pytest), a program in an environment, debugpy
    // listened for.
    virtual void debug_pytest(const std::string& root, const std::string& id, const std::vector<std::string>& args = {}, const std::vector<std::string>& env = {}, const std::string& module = "pytest") = 0;
    virtual void debug_once_in(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env) = 0;
    virtual void debug_python_listen(i64 port, int wait_s) = 0;
    // An expression that calls a function of that program, evaluated at each
    // of its stops, `then` given what it returned ("": it could not be called).
    virtual void debug_call_at_stops(const std::string& program, const std::string& expression, std::function<void(const std::string&)> then) = 0;

    // A simulation debugged line by line, by blit's adapter (simdap.cpp)
    // started in the project's folder and given `arguments`; before each of
    // its stops `stopped` is given the design's time (ps) and the waves
    // written as far as there ("": none; `making`: they are being made, and
    // it is told again once they are there). Whether one is being debugged.
    virtual void debug_sim(const std::string& root, const std::string& arguments, std::function<void(u64 ps, const std::string& waves, bool making)> stopped) = 0;
    virtual bool debug_simulation() = 0;
    // F5 with an HDL file in front: its project's simulation (false: it says none).
    virtual bool debug_sim_here() = 0;

    // blit's own scripts debugged (appscriptdebug.hpp): `serve` takes the
    // Debug tab's requests, `begun` is given what takes the answers. Whether
    // they are; and F5 with one of them in front (false: it is none).
    virtual void debug_scripts(std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun) = 0;
    virtual bool debugging_scripts() = 0;
    virtual bool debug_scripts_here() = 0;

    // A notebook's cell debugged (appcelldebug.hpp; Debugger::debug_cell),
    // and F5 with its cursor in one (false: it is in none).
    virtual void debug_cell(const std::string& name, std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun, std::function<void()> again) = 0;
    virtual bool debug_cell_here() = 0;

    // A core dump debugged with its program.
    virtual void debug_core(const std::string& program, const std::string& core) = 0;
    // The same for one systemd keeps, of that process on `dir`'s machine.
    virtual void debug_core_kept(const std::string& dir, const std::string& exe, i64 pid) = 0;

    // The folder worked in changed: what Debug ran in the last one forgotten.
    virtual void debug_forget(const std::string& was, const std::string& now) = 0;

    // F5's board debugged with its probe connecting under reset.
    virtual void debug_under_reset() = 0;

    // A board's stream's tab (linktab.hpp: an RTT channel, its semihosting
    // output) in the terminals' split, its crash dumps decoded as `crash`
    // says (focus: the keyboard on it): its tab's number; the board F5's
    // session debugs, by its run configuration's name ("": none).
    virtual u64 link_tab_open(LinkSpec spec, const CrashOptions& crash, bool focus) = 0;
    virtual std::string debug_board_name() = 0;

    // The debugger's breakpoints of blit's own (a measurement's): one put on
    // a line (from 0) of the file in front (false: one is there already),
    // one taken away (a file's line, from 0, where it is now), all of them
    // taken away, the lines of a file they are on now; where the program
    // stopped (the top frame's file and line, from 1; false: not known); a
    // command run as the debug console runs one ("continue").
    virtual bool debug_temp_break(u32 line) = 0;
    virtual void debug_temp_drop(const std::string& path, u32 line) = 0;
    virtual void debug_temp_clear() = 0;
    virtual std::vector<u32> debug_temp_lines(const std::string& path) = 0;
    virtual bool debug_stop_place(std::string* path, u32* line) = 0;
    virtual void debug_command(const std::string& what) = 0;

    // The debugger's console in the bottom panel.
    virtual void debug_console(bool toggle) = 0;

    // What the language servers' part asks of the debugger: whether it is
    // stopped, a value or a peripheral's register under the pointer.
    virtual bool debug_stopped() = 0;
    virtual bool debug_hover_value(const std::string& expr, std::function<void(std::string value, std::string type)> then) = 0;
    // The register named at a byte of a tab's line, whichever way its source
    // spells it (appregs.cpp): its peripheral's name and its own.
    virtual bool register_at(const Doc& d, u64 line, size_t at, std::string* periph, std::string* reg) = 0;
    virtual bool debug_periph_hover(const std::string& periph, const std::string& reg, std::function<void(std::vector<std::string>)> then) = 0;

    // What the debugger asks (appdebug.hpp): the count that changes with its
    // breakpoints, Debug tab and stopped line; its Debug tab shown; a source
    // path mapped, the maps learnt this session and one chosen; a file opened
    // at a line for it (beside: not in the terminals' split or over the
    // console, the split `back` sooner); Python's adapter, debugpy ready and
    // why not, and where blit's copy of it is for a folder's Python that has none ("": it has); a board's stop told to the RTOS, embedded and PlatformIO tabs.
    virtual u64& debug_gen() = 0;
    virtual void panel_show_debug() = 0;
    virtual std::string path_mapped(const std::string& path) = 0;
    virtual std::vector<std::pair<std::string, std::string>> paths_learned() = 0;
    virtual void path_choose(const std::string& from, const std::string& to) = 0;
    virtual void debug_open_at(const std::string& path, u64 line, bool beside, bool when_read, u64 back) = 0;
    virtual std::string py_adapter(const std::string& dir, std::string* python) = 0;
    virtual bool py_debug_ready(const std::string& dir, std::function<void()> then) = 0;
    virtual std::string py_debugpy_why(const std::string& remote) = 0;
    virtual std::string py_debugpy_at(const std::string& dir) = 0;
    virtual void board_stopped_tell(bool stopped) = 0;
};

}  // namespace blit

#pragma once
// Debugging in the window (appdebug.cpp, appdebugview.cpp; debugger.hpp has
// the debugger's own state and logic): the debugger made and lent the rest of
// blit (its Host), the gutter's breakpoints clicked, the line it stopped on
// and the values drawn in the views, the debug console's tab, F5 asked about
// first where it must be, the board's peripherals and live watch keys, a
// paused Python program's values as tables, pictures and views of their own, a
// bundle of the session to share, the threads by stack. A feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_events.h>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "docsaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "pythonaccess.hpp"
#include "scriptaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "testaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Debugger;
struct DebugProbeNote;
struct FrameDesc;
struct Svd;
namespace json {
class Value;
}

class DebugFeature {
public:
    DebugFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                 DebugAccess& debug, BoardAccess& board, PythonAccess& python, NotebookAccess& notebooks, ScriptAccess& scripts, DocsAccess& pages,
                 TestAccess& tests, PerfAccess& perf, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                 SessionAccess& session);
    ~DebugFeature();
    DebugFeature(const DebugFeature&) = delete;
    DebugFeature& operator=(const DebugFeature&) = delete;

    // The debugger made (as blit starts), and let go of (as it ends: where
    // App let go of it, before the splits and their documents); whether it is.
    void create();
    void gone();
    bool made() const { return ui_ != nullptr; }
    // The debugger itself: what the commands and the tests ask of it that
    // this need not wrap.
    Debugger& dbg() const;

    // Its state as the rest of blit asks it: paused; which stop (one told
    // from the next); a Run to here's lines in a file; where it stopped;
    // the gutter's mark on a line and the breakpoints' lines (the scroll
    // bar's marks); the debug console's tab; a session's breakpoints and
    // watches taken back; what Debug and Profile would run.
    bool stopped() const;
    u64 stops() const;
    std::vector<u32> temp_lines(const std::string& path) const;
    bool stop_place(std::string* path, u32* line) const;
    u32 gutter(const Doc& d, u64 line);
    std::vector<u64> break_lines(const Doc& d);
    bool console_doc(const Doc& d) const;
    void session_take(const std::vector<std::string>& lines);
    void target(std::string* program, std::string* args, std::string* cwd) const;
    std::string target() const;  // (the tests: program, arguments, folder, environment)

    // F5: a session begun (asked first about a folder not trusted, a
    // Python file the run configuration does not run); a click in the
    // gutter; the line it stopped on and the values in each view; the
    // debug console's tab (toggle: back to the split the keyboard came
    // from); the tests' wait for a state.
    void start();
    bool gutter_click(const SDL_MouseButtonEvent& b);
    void marks(FrameDesc& fd);
    void console(bool toggle);
    void wait(const std::string& state);

    // A board: its session ending, the probe let go of (then); a session
    // holding the probe a flash or a Board action needs, asked first
    // ("Stop debugging, WHAT", and debug again); a stop passed over on the
    // way to main; stopped; its fault's title; its SVD; the peripherals
    // tab and its keys, the live watch's; "Probe this".
    bool board_ending() const;
    void board_free(std::function<void()> then);
    bool board_holding(const std::string& what, bool again, std::function<void()> go);
    bool board_stopped(const json::Value& body);
    bool board_stopped();
    std::string fault_title();
    const Svd* svd_now();
    void periph_open();
    bool periph_key(const SDL_KeyboardEvent& k);
    bool live_key(const SDL_KeyboardEvent& k);
    void probe_here();
    std::vector<DebugProbeNote> probe_notes(u32 vi) const;

    // "Debug the CMake configure"; a bundle of the session to share; the
    // paused program's threads by stack, their locks and holders.
    void cmake_configure();
    void bundle();
    void threads_show();

    // A paused Python program's value: as a table (plot: its first column
    // plotted), its array plotted, the value at the cursor (else the
    // notebook's), the array at the cursor as a picture (else the
    // notebook's); and any program's value in a view of its own
    // (blit.debug.view), or as a graph of its links.
    void value_table(const std::string& expr, bool plot = false);
    void value_plot();
    void value_at_cursor();
    void array_picture();
    void value_view(bool graph);

private:
    struct Host;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    BoardAccess& board_;
    PythonAccess& python_;
    NotebookAccess& notebooks_;
    ScriptAccess& scripts_;
    DocsAccess& pages_;
    TestAccess& tests_;
    PerfAccess& perf_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    std::shared_ptr<Host> ui_;
};

}  // namespace blit

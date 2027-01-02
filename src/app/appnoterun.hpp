#pragma once
// Runnable cells in notes: a Markdown file's fenced code run in a kernel
// for each language in it (the project's Python, a shell, Lua, C and C++
// through a compiler, the MATLAB blit keeps running, any Jupyter kernel),
// which keep their state from cell to cell while the note is open,
// side by side. What a cell gives is saved in the note under it as it comes
// (noteoutput.hpp: text, errors, tables, formulas; pictures in files), and
// is said to be out of date once the cell, or one above it, has changed.
// Nothing runs but what is asked for: opening a note starts nothing. A cell
// made of other blocks runs with them in it; one whose code, and what it
// uses, is as it was when it last ran is passed over by "Run the stale
// cells" (note_cells_due).
//
// A SQL cell has no kernel of its own. DuckDB runs it in the kernel that has
// the data frames it names, where they are; those that other kernels have
// are shared with that one through buffers both map (kerneldata.hpp), and
// rows given a name (-- blit: as NAME) are a data frame in every kernel of
// the note's from then on. One that names a database (note_database) is run
// there instead (appsql.hpp), and its rows stay under it.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frame.hpp"
#include "grid.hpp"
#include "inputaccess.hpp"
#include "kernel.hpp"
#include "layoutaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class Kernel;
class NotebookFeature;
class NotesFeature;
struct DatabaseSaid;  // (kernelsql.hpp)
struct FrameDesc;

class NoteRunFeature {
public:
    NoteRunFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python, LayoutAccess& layout,
                   InputAccess& input, MatlabAccess& matlab, NotesFeature& notes, NotebookFeature& notebooks);
    ~NoteRunFeature();
    NoteRunFeature(const NoteRunFeature&) = delete;
    NoteRunFeature& operator=(const NoteRunFeature&) = delete;

    // Whether the file in front is one whose cells this runs (Markdown), so
    // that the notebooks' commands are for it.
    bool here() const;
    enum Do : u8 { kRun, kRunStay, kAll, kStale, kAbove, kBelow, kNext, kPrevious, kClear, kClearAll };
    void run(Do what);
    bool debug_cell(bool quiet);  // the cursor's cell run under the debugger (appcelldebug.hpp); false: the cursor is in none
    Kernel* idle_kernel(u64 line);  // that of the cell at a line, when it is running and idle, else null
    void interrupt();      // Ctrl+C in the kernel of the cursor's cell; in none, in each that runs
    void restart();        // likewise: ended and started again, with nothing defined
    void variables();      // its variables, in a table that follows its runs
    void choose_kernel();  // for the language of the cursor's cell
    // A step of a runbook (apprunbook.cpp): the cells whose first lines are in
    // [from, to) run in a file open in a tab, in front or not, and `done` told
    // once what they gave is in its text: whether all ran without an error,
    // the last thing said if one did not, how long they took. False: none was
    // started (the user was told), and it is not told.
    bool run_lines(u64 doc, u32 from, u32 to, std::function<void(bool ok, const std::string& said, u64 ns)> done);

    // For what goes with a note's cells (sliders, pins). Whether this runs a
    // file's; whether a line is in one; that one run again where the cursor
    // stays, or for a block that is a part of others, those (false: it was not); whether a cell runs or is to, the one a line
    // is in or any (kAnyLine); where a picture it gave is.
    static constexpr u64 kAnyLine = ~0ull;
    bool runs(const Doc& d) const;
    bool in_cell(Doc& d, u64 line);
    bool rerun(Doc& d, u64 line);
    bool busy(Doc& d, u64 line = kAnyLine);
    // Its cells that wait for a line to be typed (one a kernel), each with the
    // last line it has there; what one is given (as NotebookFeature's).
    struct Asking {
        KernelAsk ask;
        u64 line = 0;
    };
    std::vector<Asking> asks(Doc& d);
    void answer(Doc& d, u64 key, const std::string& text, bool end);
    std::string picture_file(const Doc& d, const std::string& name) const;
    void value_at_cursor(bool picture);  // the name at the cursor, in its cell's kernel; in a SQL cell, all the rows it gave

    void costs();          // what each cell took, in a table
    // Kernels that go on without blit (as NotebookFeature's).
    void rejoin(Doc& d, const KernelKept& k);
    void looked_for(Doc& d);
    void leave(u64 doc);

    // Shift+Enter and Ctrl+Enter (Cmd+Enter) with the cursor in a cell of a note of the notes folders.
    bool key(const SDL_KeyboardEvent& k);
    // A link in what a cell gave clicked ("cell:2:3", "trace:PATH:N"): to
    // that line. `line`: a line of the output it is in.
    void go(u64 doc, const std::string& link, u64 line);

    void sync();  // what the kernels have said, taken in
    int wait_ms() const;
    void tick();
    void forget(u64 doc);  // its tab is closed: its kernels end (and the pictures no note has any more go)
    void marks(FrameDesc& fd, Font& font);  // (each frame) what is said after a cell's first line
    // Its kernels, for the status bar ("" none); *lost: one went with its machine's connection.
    std::string status(const Doc& d, bool* lost) const;

    std::string dump(const std::string& what);  // (the tests)
    bool settled();                             // (the tests: nothing runs, waits or is being written)
    bool started();                             // (the tests: a cell runs, and has given something)

private:
    struct Run;
    struct Runner;
    struct Note;
    struct At;
    struct Asked;
    struct SqlAsked;
    void asked_over();
    Doc* front() const;
    Note& note(Doc& d);
    Note* known(u64 doc) const;
    At aligned(Doc& d, Note& n) const;
    size_t cell_at_cursor(const Doc& d, const At& at) const;
    std::string kernel_at_cursor(Doc& d, Note& n) const;
    bool queue(Doc& d, Note& n, const At& at, const std::vector<size_t>& cells, bool debug = false);
    void run_due(Doc& d, Note& n);
    bool read_files(Doc& d, Note& n, const std::vector<std::string>& names, std::function<void(Doc&, Note&)> then = {});
    void next(Doc& d, Note& n);
    std::vector<std::string> begin(Doc& d, Note& n, const std::shared_ptr<Run>& run);
    void send(Doc& d, Note& n, const std::shared_ptr<Run>& run);
    void sql_plan_for(Doc& d, Note& n, const std::shared_ptr<Run>& run);
    void sql_send(Doc& d, Note& n, const std::shared_ptr<Run>& run, const SqlAsked& asked);
    void sql_failed(Doc& d, Note& n, const std::shared_ptr<Run>& run, const std::string& why);
    static bool sql_here(const Note& n, const std::string& kernel);
    static std::string runs_in(const Note& n, const std::string& kernel);
    static std::shared_ptr<Run> let_go(Note& n, Runner& r);
    void stop_run(Note& n, const std::shared_ptr<Run>& run);
    static void give_rows(Note& n, Runner& r);
    void database_send(Doc& d, Note& n, const std::shared_ptr<Run>& run);
    void database_said(u64 doc, const std::shared_ptr<Run>& run, const DatabaseSaid& said);
    void debug_begin(Doc& d, const std::shared_ptr<Run>& run);
    void debug_again(u64 doc, u64 key);
    void queue_debug(Doc& d, Note& n, const At& at, size_t cell);
    Kernel::Owner owner(const Doc& d, const Note& n, const Runner& r) const;
    u64 cell_before(Doc& d, Note& n, const std::string& kernel, const std::string& code, size_t place) const;
    void keep_up(Doc& d, Note& n);
    void costs_shown(Doc& d, Note& n, bool asked);
    void finish(Doc& d, Note& n);
    bool ready(Doc& d, Note& n, Runner& r);
    bool start(Doc& d, Note& n, Runner& r);
    void look_for_kernel(Doc& d, Runner& r);
    void drop(Note& n, const Runner& r, const std::string& why);
    void heard(Doc& d, Note& n, Runner& r);
    void event(Doc& d, Note& n, Runner& r, const Kernel::Event& e);
    void heard_all(Doc& d, Note& n);
    void matlab_said(u64 doc, const std::shared_ptr<Run>& run, const MatlabSaid& e);
    void no_matlab(Doc& d, Note& n, Runner& r);
    void ended(Doc& d, Note& n, Runner& r, const std::string& why, bool lost);
    bool put(Doc& d, Note& n, Run& run);
    void edit(Doc& d, u64 from, u64 to, const std::string& text);
    void clear(Doc& d, Note& n, const At& at, const std::vector<size_t>& cells);
    void go_cell(Doc& d, const At& at, size_t from, int way);
    void show_line(Doc& d, u64 line);
    void variables_shown(Doc& d, Runner& r, const std::string& json);
    void chosen_read(const Doc& d, Runner& r) const;
    void chosen_keep(const Doc& d, const Runner& r) const;

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    LayoutAccess& layout_;
    InputAccess& input_;
    MatlabAccess& matlab_;
    NotesFeature& notes_;
    NotebookFeature& notebooks_;
    std::map<u64, std::unique_ptr<Note>> open_;  // (by their tabs' numbers)
    std::vector<GridNote> marks_[kMaxViews];
    std::vector<Asked> asked_;  // what run_lines started, not over yet
};

}  // namespace blit

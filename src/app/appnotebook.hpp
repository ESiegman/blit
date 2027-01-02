#pragma once
// Jupyter notebooks: an .ipynb opened as the script of its cells, saved back
// as the notebook, its outputs shown; a cell run in its kernel (or a script's
// # %% cells in the Python console, a MATLAB script's %% sections in MATLAB);
// the kernel's variables: a feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "bufferaccess.hpp"
#include "cellcost.hpp"
#include "buildaccess.hpp"
#include "docsaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "inputaccess.hpp"
#include "inspect.hpp"
#include "kernel.hpp"
#include "layoutaccess.hpp"
#include "matlabaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
struct NotebookCell;
struct NotebookPage;
struct PinnedCell;
struct CellToDebug;
struct DatabaseAsk;   // (kernelsql.hpp)
struct DatabaseSaid;

// What is done to a script's "# %%" cells (a notebook's, or any): run and
// stay, run those above or from here down, insert, delete, move, split,
// merge, make code or Markdown, go to the next or the one before, and clear
// a notebook's outputs.
enum class CellOp : u8 { kRunStay, kRunInsert, kRunAbove, kRunBelow, kInsertAbove, kInsertBelow, kDelete, kMoveUp, kMoveDown, kSplit, kMerge, kCode, kMarkdown, kNext, kPrevious, kClear, kClearAll, kBrowser };

std::string docs_man_text(std::string_view text);  // a man page's (or pydoc's) plain text as Markdown (appdocs.cpp)

// Where a value asked of a kernel comes from, for value_shown: the file the
// kernel is for, what asks it for a table's rows, and a large array's parts
// asked for and waited for (by the id each was asked with).
struct KernelValues {
    std::string path;
    Kernel::Ask ask;
    std::map<u64, InspectRemote::Done>* parts = nullptr;
    std::function<void(u64 of, int y0, int y1, int x0, int x1, int step, InspectRemote::Done done)> fetch;
};

class NotebookFeature {
public:
    NotebookFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                    PythonAccess& python, NotebookAccess& notebooks, MatlabAccess& matlab, DocsAccess& pages, FrameAccess& frame,
                    LayoutAccess& layout, InputAccess& input, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), python_(python), notebooks_(notebooks),
          matlab_(matlab), pages_(pages), frame_(frame), layout_(layout), input_(input), views_(views) {}
    void complete_ask(u64 anchor);  // the kernel asked what it would complete at the cursor
    Kernel* idle_kernel();  // that of the notebook in front, when it is running and idle, else null
    bool kernel_up();  // the document in front is a notebook whose kernel is running, and idle
    bool help_value(Doc& d, const std::string& expr);  // (appnotebook.cpp: K with a notebook's kernel)
    bool load(Doc& d);
    bool save(Doc& d, std::string* err, unsigned flags = 0);
    std::string json_of(Doc& d);
    bool made_new(Doc& d);  // (a new notebook: one empty cell)
    bool debug_cell(bool quiet);  // the cell at the cursor run under the debugger, its turn come (appcelldebug.hpp); false: the cursor is in none
    void nb_debug(CellToDebug cell);
    void script_kernel();  // a Python script's # %% cells in a kernel of its own, the notebook's view beside it
    static bool script(const Doc& d);  // (its # %% cells run so: saved as its text)
    // For what goes with a file's cells (sliders, pins; not a note's, which
    // are NoteRunFeature's). Whether it has any, by its language and its
    // text; the code ones, in order, each with what it gave (null: nothing;
    // `busy`: it runs, or is to); the one a line is in run again where the
    // cursor stays, a script's kernel started for it as "Run the cell in a
    // kernel" does (false: it was not, and why was said); whether any cell runs.
    struct Gave {
        std::shared_ptr<const std::string> outputs;
        i64 count = -1;
        bool busy = false;
    };
    bool has_cells(const Doc& d);
    void code_cells(const Doc& d, std::vector<PinnedCell>* cells, std::vector<Gave>* gave);
    bool rerun(Doc& d, u64 line);
    static bool busy(const Doc& d);
    // A cell of it that waits for a line to be typed, and the last line of
    // it there (appcellinput.cpp's box is under it); the line it is given
    // (`end`: none, as Ctrl+D in a terminal).
    static const KernelAsk* asks(const Doc& d, u64* line);
    static void answer(Doc& d, const std::string& text, bool end);
    bool kernels_idle();  // (the tests: in no file)
    bool run_cell();
    bool cell(CellOp op);
    // The cells of a file (a notebook, or a script with "# %%" cells) as they
    // are now with what each gave, for a page of all of it (notebookhtml.hpp;
    // false: it has none). Its folder and the project's Python there, once
    // that is known; a list of outputs with the plots in them made live by
    // it, on a worker ("": why not; `notes`: what else went wrong).
    bool page_of(Doc& d, NotebookPage* out);
    void with_python(const Doc& d, std::function<void(const std::string& folder, const std::string& python)> then);
    static std::string live_outputs(const std::string& folder, const std::string& python, const std::string& outputs, std::stop_token stop, std::vector<std::string>* notes, std::string* why);
    std::string cell_dump();
    void trace_go(u64 source, const std::string& link);  // a traceback's place in a notebook's output: "trace:path:N", "cell:COUNT:N"
    // (A remote kernel's array as a picture: its overview no larger than this
    // a side, its parts fetched as they come on show.)
    static constexpr int kPictureFit = 1024;
    void value_at_cursor(bool picture = false);
    std::string expr_at_cursor();  // the expression chosen, else the dotted name under the cursor
    void variables();  // "Show the notebook's variables": its kernel's, in a table that follows its runs
    bool key(const SDL_KeyboardEvent& k);
    void marks(FrameDesc& fd, Font& font);  // (each frame) a code cell's notes after its first line
    std::string dump();
    std::string cells_dump();
    bool model(const Doc& d, u64* gen, std::shared_ptr<const std::vector<NotebookCell>>* cells = nullptr, std::string* lang = nullptr,
    std::shared_ptr<const std::map<std::string, std::string>>* widgets = nullptr) const;
    bool set_outputs(Doc& d, size_t cell, std::string_view outputs, i64 count);
    void run_all();
    void run_stale();
    void gather();
    void interrupt();
    void restart();
    void choose_kernel();  // "Choose the notebook's kernel…": blit's own, a Jupyter kernelspec, a Jupyter server's
    void sync();
    int wait_ms() const;  // (a running cell's outputs, put in the model a few times a second: until the next)
    void tick();
    void forget(const Doc& d);
    bool kernel_wait(bool started);
    bool kernel_end_wait();
    std::string kernel_dump();
    std::string kernel_status(Doc& d, bool* lost);
    void connections();  // (a connection has come up or gone: a kernel that went with it, said)

    // A kernel's answers shown, for any that has one (a note's cells,
    // appnoterun.cpp): a value in its tab (a table, a picture, a page); its
    // variables as a table, in the tab `tab` where that is still open (its
    // number, or the new one's), `enter` told of the one chosen.
    void value_shown(const KernelValues& from, const std::string& json_line);
    // The rows a SQL cell gave (kerneldata.hpp), from the buffer at `path`
    // on the machine of the file `of`, in a table: here, read where they
    // are. False: on another machine, to be asked of its kernel.
    bool rows_shown(const std::string& of, const std::string& path, const std::string& title);
    // A SQL cell that names a database (kernelsql.hpp), for any that has cells.
    void database_run(DatabaseAsk ask);
    u64 database_rows(u64 tab, const std::string& title, std::shared_ptr<TableSource> rows);
    // What MATLAB printed, its error or a figure, as Jupyter's JSON has an output ("" none).
    std::string matlab_output(const MatlabSaid& e) const;
    u64 variables_shown(const std::string& of, const std::string& json_line, u64 tab, std::function<void(const std::string&)> enter);

    // What cells took, as a table, for any that runs them: in the tab `tab`
    // where that is still open, else (asked) in a new one; its number.
    u64 costs_shown(const Doc& d, const std::vector<CellCostRow>& rows, u64 tab, bool asked);
    void costs();  // "Show each cell's time and memory"

    // Kernels that go on without blit (kernelkeep.hpp): whether this window
    // leaves any, and the files whose kernel is being looked for (their
    // cells wait till it is known: appkeptkernels.cpp).
    struct Keeping {
        bool on = false;
        std::set<u64> looking;
    } keeping;
    Kernel::Owner kernel_owner(const Doc& d, const std::string& kind, const std::string& lang, const std::string& jupyter) const;
    void rejoin(Doc& d, const KernelKept& k);
    void looked_for(Doc& d);
    void leave(const Doc& d);

    u64 spent_ns = 0;  // (for the tests: the main thread's time taking in what kernels said)

private:
    void complete_answer(Doc& d, const std::string& json);
    bool console_takes(const Doc& d);
    void outputs_page(const Doc& d, size_t cell, std::shared_ptr<const std::string> outputs);
    bool matlab_here(const Doc& d);  // a MATLAB script with %% sections (run in MATLAB, as a notebook's cells)
    bool matlab_begin(Doc& d);
    void matlab_said(u64 doc, u64 key, const MatlabSaid& e);
    void database_begin(Doc& d);
    void database_said(u64 doc, const std::stop_source& run, const DatabaseSaid& said);
    void value_shown(Doc& d, const std::string& json_line);
    void variables_shown(Doc& d, const std::string& csv);
    bool runs(const Doc& d);
    bool script_begin(Doc& d, bool quiet = false);
    void queue(Doc& d, const std::vector<size_t>& cells, bool debug = false);
    void debug_begin(Doc& d);
    void debug_again(u64 doc, u64 key);
    bool start(Doc& d);
    void script_tab(Doc& d);
    u64 cell_before(Doc& d, const std::string& code, size_t at, bool busy);
    void keep_up(Doc& d);
    void costs_shown(Doc& d, bool asked);
    void next(Doc& d);
    std::vector<size_t> stale_cells(Doc& d, size_t after = ~size_t{0});
    void use_kernel(Doc& d, const std::string& jupyter, const std::string& kernel);
    void jupyter_read(Doc& d);
    void jupyter_keep(Doc& d);
    std::string host_down(const Doc& d);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    PythonAccess& python_;
    NotebookAccess& notebooks_;
    MatlabAccess& matlab_;
    DocsAccess& pages_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    ViewAccess& views_;
    std::vector<GridNote> notes_[kMaxViews];
};

}  // namespace blit

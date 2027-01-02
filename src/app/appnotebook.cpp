// Jupyter notebooks: an .ipynb opened as the script of its cells (each
// after a "# %%" line, notebook.hpp), saved back as the notebook, its saved
// outputs shown after the cells they are of, in a line, and in full in the
// notebook's view beside it (appmarkdown.cpp, nbview.cpp); and a cell run
// (Shift+Return in a notebook; "Run the cell" in any script with "# %%"
// cells), the cursor to the next: a notebook's in its kernel, any other
// script's in the Python console.
//
// The cells as read (or last saved, or given outputs by whatever ran them:
// nb_set_outputs, the kernel) are the notebook's model, shared with the
// view's worker: it is never changed, only replaced.
//
// A notebook's kernel (kernel.hpp) is started the first time one of its
// cells runs, and ends with its tab. Cells wait their turn, and run one at
// a time, with the code they had when they were run; the model's cell for
// one is known by a key, however the script changes meanwhile. When it
// starts its outputs go, as Jupyter's do, and what it gives comes into the
// model as it comes; the notebook has changed. An error (an interrupt is
// one) and the cells still waiting do not run, as in Jupyter.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <atomic>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <set>

#include "appnotebook.hpp"
#include "cellpins.hpp"
#include "appmatlab.hpp"
#include "apppython.hpp"
#include "doc.hpp"
#include "arrowtable.hpp"
#include "builds.hpp"
#include "lsp.hpp"
#include "paths.hpp"
#include "projenv.hpp"
#include "fsio.hpp"
#include "inspect.hpp"
#include "celldebug.hpp"
#include "kernel.hpp"
#include "base64.hpp"
#include "kernelsql.hpp"
#include "kerneltable.hpp"
#include "matlabsession.hpp"
#include "matlabui.hpp"
#include "strutil.hpp"
#include "look.hpp"
#include "missing.hpp"
#include "notebook.hpp"
#include "notebookhtml.hpp"
#include "shell.hpp"
#include "uri.hpp"
#include "variants.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "table.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wake.hpp"
#include "webplots.hpp"

namespace blit {

namespace {
std::atomic<u64> models{0};  // (each model made, counted: what the view has drawn is known by it)

// A kernel has said something (nb_sync takes it).
void kernel_wake() {
    post_wake(Wake::kNotebook);
}

// The model as the script's cells are now: each cell's own (as
// notebook_match pairs them), or a new one's with nothing; one taken away
// is let go of.
std::vector<NotebookCell> aligned(const std::vector<NotebookCell>& now, const std::vector<NotebookCell>& model) {
    const std::vector<CellMatch> match = notebook_match(now, model);
    std::vector<NotebookCell> out;
    out.reserve(now.size());
    for (size_t i = 0; i < now.size(); ++i) {
        if (match[i].at >= 0) {
            out.push_back(model[static_cast<size_t>(match[i].at)]);
        } else {
            out.emplace_back();
            out.back().kind = now[i].kind;
            out.back().source = now[i].source;
        }
    }
    return out;
}
}  // namespace

// A notebook's folder (one not saved yet: `otherwise`).
static std::string nb_folder(const Doc& d, const std::string& otherwise) {
    const std::string path = d.ed.path.empty() ? std::string() : is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path);
    return path.empty() ? otherwise : parent_of(path);
}

struct NotebookTab {
    // A Python script's "# %%" cells run in a kernel (nb_script_kernel): its
    // outputs drawn in the view and kept while it is open, the file saved
    // as its text.
    bool script = false;
    u64 values = 0;        // ("Show the value at the cursor": the last asked)
    u32 values_due = 0;    // (and how many have not answered yet)
    u64 vars_doc = 0;      // ("Show the notebook's variables": its tab, asked again after each run)
    struct Completing {
        u64 id = 0, from = 0, anchor = 0, cursor = 0;  // the last asked; its cell's start, the word's, the cursor's
    } complete;
    std::map<u64, InspectRemote::Done> parts;  // (a remote kernel's arrays as pictures: their parts asked for, by id)
    std::string original;  // the notebook as last read or written
    std::shared_ptr<const std::vector<NotebookCell>> cells = std::make_shared<const std::vector<NotebookCell>>();  // its cells and their outputs
    u64 gen = ++models;    // (counts up as they change)
    std::string lang = "python";  // its code's language
    std::shared_ptr<const std::map<std::string, std::string>> widgets;  // its widgets, as it keeps their state (notebook_widgets)
    // The notes after the cells on show, as of the text's revision and the
    // model's (and the font's generation: the cells hold its glyphs).
    u64 noted_rev = ~0ull, noted_gen = ~0ull;
    u32 noted_font = ~0u;
    bool noted_costs = false;
    std::vector<GridNote> notes;
    std::vector<std::vector<u32>> cells_of_notes;
    std::vector<std::string> texts;  // (for the tests: "line: what")
    // Its kernel (null: none yet, or it has ended), what it is (IPython or
    // Python, its version); the cells waiting their turn (their keys, and
    // the code they were run with); the one running, and what it has given
    // so far (its count, its outputs, and that they are to go when the next
    // comes: clear_output(wait=True)).
    std::unique_ptr<Kernel> kernel;
    // A Jupyter kernel's, in place of blit's own (the helper a bridge to it):
    // a kernelspec's name, or a Jupyter server's URL and the kernelspec
    // there (empty: its default). Kept in blit's cache by the notebook's
    // path, not in the notebook (a server's token is no file's business).
    std::string jupyter, jupyter_kernel;
    bool jupyter_read = false;
    std::string lost;  // the machine whose connection its kernel went with (until one starts again)
    bool ipython = false;
    std::string version, python;  // (and the program it runs in)
    struct Run {
        u64 key = 0;
        std::string code;
        u32 at = 0;  // (its place among the cells, as it was asked for)
        bool saved = false;  // (one run before: its outputs are in the file)
        bool debug = false;  // (under the debugger)
        u64 asked = 0;       // (when: now_ns(); 0: before this blit was here)
        std::optional<std::stop_source> database = {};  // (it runs on a database, in no kernel: what stops it)
    };
    std::deque<Run> waiting;
    Run running;
    u64 asked_ns = 0;  // (when the running one was asked for, or a line for one answered since)
    std::optional<KernelAsk> asks;  // (it waits for a line to be typed)
    u64 debug_again = 0;  // (the cell debugged from its start again, once it has ended)
    bool started = false;
    i64 count = -1;
    NotebookOutputs outs;
    bool clear_next = false;
    u64 keys = 0;
    // (Its outputs as they come are put in the model a few times a second:
    // when they last were, and that more have come since.)
    u64 put_ns = 0;
    bool put_due = false;
    // Each run of a cell, in order, with the names each of its statements
    // read, bound and changed in place (the kernel's, from its text) and
    // those it changed that its text did not say; each name's last run to
    // write it. A cell that reads a name written since it ran is stale; the
    // code behind a result is gathered back from it.
    struct Stmt {
        u32 first = 0, last = 0;  // (its lines in the code run, from 1)
        std::vector<std::string> reads, defs, mods;
    };
    struct Ran {
        u64 key = 0, seq = 0;
        std::string code;
        std::vector<Stmt> stmts;
        std::vector<std::string> changed;
    };
    std::vector<Ran> history;
    std::map<u64, std::pair<std::string, std::string>> rows;  // (a SQL cell's, by its key: the buffer they are in, what the table of them is called)
    struct Rows {
        std::shared_ptr<TableSource> rows;
        std::string title;
        u64 tab = 0;  // (they are shown in)
    };
    std::map<u64, Rows> database_rows;  // (those of a cell on a database, by its key)
    std::map<std::string, std::pair<u64, u64>> wrote;  // name: (the run's seq, its cell's key)
    u64 seq = 0;
    bool reacting = false;  // (notebook.reactive: the stale cells below one that ran, being run)
    // A kernel that went on without blit, joined again (rejoin): what it
    // ran before is being taken in (each cell of it by its number there: its key here).
    bool past = false;
    std::map<u64, u64> past_cells;
    bool view_due = false;  // (a script's: its view beside it once it is in front)
    // What each cell took, its last run and the one before (by its key).
    std::map<u64, CellCosts> costs;
    u64 began_ns = 0;  // (a MATLAB section's: when it was sent)
    u64 costs_doc = 0;  // ("Show each cell's time and memory": its tab, made again after each run)
};

// ---------------------------------------------------------------- stale cells

namespace {
// What a run of a cell read before binding it itself, and all it wrote.
std::set<std::string> run_reads(const NotebookTab::Ran& r) {
    std::set<std::string> reads, bound;
    for (const NotebookTab::Stmt& s : r.stmts) {
        for (const std::string& n : s.reads)
            if (!bound.contains(n)) reads.insert(n);
        bound.insert(s.defs.begin(), s.defs.end());
    }
    return reads;
}
std::set<std::string> run_writes(const NotebookTab::Ran& r) {
    std::set<std::string> w(r.changed.begin(), r.changed.end());
    for (const NotebookTab::Stmt& s : r.stmts) w.insert(s.defs.begin(), s.defs.end()), w.insert(s.mods.begin(), s.mods.end());
    return w;
}
const NotebookTab::Ran* last_run(const NotebookTab& nb, u64 key) {
    if (!key) return nullptr;
    for (size_t i = nb.history.size(); i-- > 0;)
        if (nb.history[i].key == key) return &nb.history[i];
    return nullptr;
}
// The names a cell read that another cell has written since it ran.
std::vector<std::string> stale_names(const NotebookTab& nb, u64 key) {
    std::vector<std::string> out;
    const NotebookTab::Ran* r = last_run(nb, key);
    if (!r) return out;
    for (const std::string& n : run_reads(*r))
        if (const auto w = nb.wrote.find(n); w != nb.wrote.end() && w->second.first > r->seq && w->second.second != key) out.push_back(n);
    return out;
}
// The kernel's done line taken in: the run kept, the names it wrote marked.
void took_run(NotebookTab& nb, u64 key, const std::string& code, const std::string& line) {
    json::Doc doc;
    if (!doc.parse(line)) return;
    NotebookTab::Ran r;
    r.key = key;
    r.seq = ++nb.seq;
    r.code = code;
    auto names = [](const json::Value& v) {
        std::vector<std::string> out;
        for (const json::Value n : v) out.emplace_back(n.str());
        return out;
    };
    for (const json::Value s : doc.root()["stmts"])
        r.stmts.push_back({static_cast<u32>(s.at(0).integer()), static_cast<u32>(s.at(1).integer()), names(s.at(2)), names(s.at(3)), names(s.at(4))});
    r.changed = names(doc.root()["changed"]);
    for (const std::string& n : run_writes(r)) nb.wrote[n] = {r.seq, key};
    nb.history.push_back(std::move(r));
    if (nb.history.size() > 4000) nb.history.erase(nb.history.begin(), nb.history.begin() + 1000);  // (the oldest let go of)
}
}  // namespace

namespace {

// The model made again, as the script's cells are now, each cell then as
// `each` makes it.
template <class F>
void remodel(Doc& d, F each) {
    NotebookTab& nb = *d.nb;
    std::vector<NotebookCell> model = aligned(notebook_cells(d.ed.buf.text(0, d.ed.buf.size())), *nb.cells);
    for (NotebookCell& c : model) each(c);
    nb.cells = std::make_shared<const std::vector<NotebookCell>>(std::move(model));
    nb.gen = ++models;
}

// How often a running cell's outputs are put in the model, and how much
// of a stream's text then (the rest when it ends, or is saved).
constexpr u64 kPutNs = 250'000'000;
constexpr size_t kPutMost = 64 << 10;

// The running cell's outputs so far, and its count, put in its cell of the
// model (with the code they are of); the notebook has changed. `cut`: a
// long stream's text only as far as the view shows it.
void put_running(Doc& d, bool busy, bool cut = false) {
    NotebookTab& nb = *d.nb;
    nb.put_ns = now_ns();
    nb.put_due = false;
    remodel(d, [&](NotebookCell& c) {
        if (c.key != nb.running.key) return;
        c.source = nb.running.code;
        nb.outs.put(&c, nb.count, cut ? kPutMost : SIZE_MAX);
        c.busy = busy;
    });
    if (!nb.script) d.ed.mark_saved_at(~0ull);  // (never the saved state again, until it is saved; a script's outputs are not saved)
}

// The cells waiting their turn let go of (an error, an interrupt, the kernel gone).
void drop_waiting(Doc& d) {
    NotebookTab& nb = *d.nb;
    nb.reacting = false;  // (nor are the cells below what runs next taken for run already)
    if (nb.waiting.empty()) return;
    nb.waiting.clear();
    remodel(d, [&](NotebookCell& c) {
        if (c.key != nb.running.key) c.busy = false;
    });
}

// Its kernel stopped and let go of, with what was asked of it: that will not
// come, and a picture waiting for a part of its array is told so.
void end_kernel(NotebookTab& nb) {
    if (nb.running.database) nb.running.database->request_stop();  // (not the kernel's, and ended with it)
    if (nb.kernel) nb.kernel->stop();
    nb.kernel.reset();
    nb.asks.reset();
    nb.values_due = 0;
    for (auto& [id, done] : std::exchange(nb.parts, {})) done({}, "the kernel has stopped");
}

}  // namespace

// Whether a cell's code is SQL that runs on a database.
static bool on_database(const std::string& code) { return is_sql_magic(code) && !sql_cell_database(code).empty(); }

// A notebook read again: each of its cells given the key of the one it was,
// by the cells as the file last had them (`original`; those of the model may
// be as they were run, not as they were saved), so that what was run, what
// is running and what waits stay those cells'.
static void keep_keys(const NotebookTab& nb, std::vector<NotebookCell>* cells) {
    std::vector<NotebookCell> was;
    std::string script;
    if (!notebook_read(nb.original, &was, &script)) was = *nb.cells;
    const std::vector<NotebookCell> keyed = aligned(was, *nb.cells);
    const std::vector<CellMatch> match = notebook_match(*cells, was);
    for (size_t i = 0; i < cells->size(); ++i) {
        if (match[i].at < 0) continue;
        NotebookCell& c = (*cells)[i];
        c.key = keyed[static_cast<size_t>(match[i].at)].key;
        c.busy = c.key && (c.key == nb.running.key || std::ranges::any_of(nb.waiting, [&](const NotebookTab::Run& w) { return w.key == c.key; }));
    }
}

// A notebook's text (as read from its file) put in its tab as the script
// of its cells. False: it is not a notebook (it stays as it is).
bool NotebookFeature::load(Doc& d) {
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    std::string script;
    std::vector<NotebookCell> cells;
    if (!notebook_read(text, &cells, &script)) return false;
    // (Read again: the same tab, so that all that is its kernel's goes on as
    // it was. Only what is the file's is put in place here.)
    const std::shared_ptr<NotebookTab> nb = d.nb ? d.nb : std::make_shared<NotebookTab>();
    if (d.nb) keep_keys(*nb, &cells);
    nb->cells = std::make_shared<const std::vector<NotebookCell>>(std::move(cells));
    nb->gen = ++models;
    nb->original = text;
    nb->lang = notebook_language(text);
    nb->widgets = std::make_shared<const std::map<std::string, std::string>>(notebook_widgets(text));
    nb->complete = {};  // (asked of the text before)
    d.ed.open_bytes(d.ed.path, script);
    d.ed.mark_saved();
    d.nb = nb;
    if (nb->running.key && nb->started) put_running(d, true, true);  // (what the running cell has given: in its cell again)
    return true;
}

// The notebook's model, for its view: how many times it has changed, and
// (unless null) its cells and its language. False: not a notebook.
bool NotebookFeature::model(const Doc& d, u64* gen, std::shared_ptr<const std::vector<NotebookCell>>* cells, std::string* lang,
                   std::shared_ptr<const std::map<std::string, std::string>>* widgets) const {
    if (!d.nb) return false;
    *gen = d.nb->gen;
    if (cells) *cells = d.nb->cells;
    if (lang) *lang = d.nb->lang;
    if (widgets) *widgets = d.nb->widgets;
    return true;
}

// A code cell of the script (by its place, from 0) given outputs (Jupyter's
// JSON list of them) and its count, as something that ran it says: the
// model's cell for it now has its text as it is, and they are what the
// view shows and what is saved. False: no such code cell, or that is not a
// list of outputs.
bool NotebookFeature::set_outputs(Doc& d, size_t cell, std::string_view outputs, i64 count) {
    if (!d.nb) return false;
    NotebookTab& nb = *d.nb;
    const std::vector<NotebookCell> now = notebook_cells(d.ed.buf.text(0, d.ed.buf.size()));
    if (cell >= now.size() || now[cell].kind != "code") return false;
    std::vector<NotebookCell> model = aligned(now, *nb.cells);
    model[cell].source = now[cell].source;
    if (!notebook_set_outputs(&model[cell], outputs, count)) return false;
    nb.cells = std::make_shared<const std::vector<NotebookCell>>(std::move(model));
    nb.gen = ++models;
    if (!nb.script) d.ed.mark_saved_at(~0ull);  // (changed: closing it, or quitting, asks first)
    status_.redraw();
    return true;
}

// A new notebook (an .ipynb that is not JSON yet: being made here) saved
// as one from now on.
bool NotebookFeature::made_new(Doc& d) {
    const std::string head = d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 4096));
    const size_t at = head.find_first_not_of(" \t\r\n");
    if (at != std::string::npos && head[at] == '{') return false;
    d.nb = std::make_shared<NotebookTab>();
    return true;
}

// The script written to the file as the notebook: each cell with its
// outputs (one changed since it ran too, as Jupyter keeps them). The model
// stays as it is (as the script's cells are now): what was run keeps its
// keys, and a cell changed since it ran is still said to be.
// (python.strip_outputs: written without the cells' outputs and counts,
// which the view keeps showing until the notebook is opened again.)
static std::vector<NotebookCell> stripped(const std::vector<NotebookCell>& cells) {
    std::vector<NotebookCell> out = cells;
    for (NotebookCell& c : out) c.outputs.reset(), c.count = -1;
    return out;
}

bool NotebookFeature::save(Doc& d, std::string* err, unsigned flags) {
    NotebookTab& nb = *d.nb;
    if (nb.running.key && nb.started) put_running(d, true);  // (all a running cell has given so far)
    const std::vector<NotebookCell> bare = workspace_.config().python_strip_outputs && nb.cells ? stripped(*nb.cells) : std::vector<NotebookCell>{};
    const std::string json = notebook_write(nb.original, d.ed.buf.text(0, d.ed.buf.size()), workspace_.config().python_strip_outputs && nb.cells ? &bare : nb.cells.get());
    if (!fs_write(d.ed.path, json, err, flags)) {
        if (!is_remote(d.ed.path)) *err = "cannot save: " + d.ed.path + " (" + *err + ")";
        return false;
    }
    nb.original = json;
    remodel(d, [](NotebookCell&) {});
    d.ed.mark_saved();
    return true;
}

// The notebook as it is to be written (to another machine, on a thread:
// appremote.cpp), and from now on what it was.
std::string NotebookFeature::json_of(Doc& d) {
    NotebookTab& nb = *d.nb;
    if (nb.running.key && nb.started) put_running(d, true);
    const std::vector<NotebookCell> bare = workspace_.config().python_strip_outputs && nb.cells ? stripped(*nb.cells) : std::vector<NotebookCell>{};
    nb.original = notebook_write(nb.original, d.ed.buf.text(0, d.ed.buf.size()), workspace_.config().python_strip_outputs && nb.cells ? &bare : nb.cells.get());
    remodel(d, [](NotebookCell&) {});
    return nb.original;
}

// A script given a notebook's model, of its "# %%" cells.
void NotebookFeature::script_tab(Doc& d) {
    auto nb = std::make_shared<NotebookTab>();
    nb->script = true;
    nb->cells = std::make_shared<const std::vector<NotebookCell>>(notebook_cells(d.ed.buf.text(0, d.ed.buf.size())));
    d.nb = std::move(nb);
}

// "Run the cell in a kernel (# %%)": a Python script's "# %%" cells run as
// a notebook's are, in a kernel of its own (its project's Python), their
// outputs in the notebook's view beside it; from then on Shift+Return and
// the cell commands run them there too. The file is saved as its text.
void NotebookFeature::script_kernel() {
    Doc& d = *docs_.front_doc();
    if (d.nb) {
        if (!run_cell()) status_.notify("The file has no # %% cells");
        return;
    }
    if (script_begin(d, false)) run_cell();
}

// A Python script's cells made a kernel's from now on (else why not said, unless quiet).
bool NotebookFeature::script_begin(Doc& d, bool quiet) {
    auto no = [&](const char* why, int level) {
        if (!quiet) status_.notify(why, level);
        return false;
    };
    if (d.drawn_over() || d.read_only) return no("Not a script", 1);
    const bool python = d.lang == "python" || d.ed.path.ends_with(".py") || d.ed.path.ends_with(".pyw");
    if (!python) return no("Only a Python script's cells run in a kernel", 1);
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    const std::vector<CellLines> lines = notebook_cell_lines(text);
    if (lines.empty() || (lines.size() == 1 && lines[0].head == lines[0].first)) return no("The file has no # %% cells", 0);
    script_tab(d);
    pages_.md_view_beside(false);  // (its view beside it, the keyboard staying here)
    return true;
}

// "Debug the cell": it waits its turn as one that is run does, and is then
// the debugger's to run (debug_begin).
bool NotebookFeature::debug_cell(bool quiet) {
    Doc& front = *docs_.front_doc();
    Doc* d = notebooks_.nb_of(front);
    if (!d) {
        // (A script's cells, for the command; F5 debugs the script itself.)
        if (quiet || front.term || !script_begin(front, true)) return false;
        d = &front;
    }
    if (d->nb->lang == "matlab") {
        if (!quiet) status_.notify("Only a Python kernel's cells are debugged here: \"Debug\" (F5) on a MATLAB file starts MATLAB's own debugger", 1);
        return !quiet;
    }
    if (d->ed.path.empty()) return status_.notify("Save the notebook first: its breakpoints are its file's", 1), true;
    const std::vector<CellLines> cells = notebook_cell_lines(d->ed.buf.text(0, d->ed.buf.size()));
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    size_t k = 0;
    while (k + 1 < cells.size() && cells[k + 1].head <= line) ++k;
    if (k >= cells.size() || !cells[k].code || cells[k].end <= cells[k].first) return false;
    queue(*d, {k}, true);
    return true;
}

void NotebookFeature::nb_debug(CellToDebug cell) { notebooks_.nb_debug(std::move(cell)); }

// The cell whose turn it is, given to the debugger, which has it run.
void NotebookFeature::debug_begin(Doc& d) {
    NotebookTab& nb = *d.nb;
    CellToDebug c;
    c.path = is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path);
    c.cell = nb.running.key;
    if (nb.jupyter.empty()) c.python_dir = nb_folder(d, workspace_.default_workdir());
    // Its tab, while the cell is still the one it runs.
    auto its = [this, id = d.id, key = c.cell]() -> Doc* {
        Doc* const x = docs_.find_doc(id);
        return x && x->nb && x->nb->kernel && x->nb->running.key == key ? x : nullptr;
    };
    c.cells = [this, id = d.id, key = c.cell, code = nb.running.code] {
        std::vector<DebugCell> out;
        const Doc* const x = docs_.find_doc(id);
        if (!x || !x->nb) return out;
        const std::string text = x->ed.buf.text(0, x->ed.buf.size());
        const std::vector<NotebookCell> now = aligned(notebook_cells(text), *x->nb->cells);
        const std::vector<CellLines> lines = notebook_cell_lines(text);
        for (size_t k = 0; k < now.size() && k < lines.size(); ++k)
            if (now[k].key == key) out.push_back({code, lines[k].first, true});  // (as it was when it was run)
            else if (lines[k].code) out.push_back({now[k].source, lines[k].first, false});
        return out;
    };
    size_t nth = 0;
    const std::vector<DebugCell> all = c.cells();
    while (nth < all.size() && !all[nth].debugged) ++nth;
    c.name = "code cell " + std::to_string(nth + 1) + " of " + std::string(path_base(c.path));
    c.tell = [this, id = d.id](std::string_view message) {
        if (const Doc* const x = docs_.find_doc(id); x && x->nb && x->nb->kernel) x->nb->kernel->dap(message);
    };
    c.run = [this, its] {
        if (const Doc* const x = its()) x->nb->kernel->run(x->nb->running.key, x->nb->running.code, notebooks_.nb_view_room(*x), workspace_.config().python_autoreload, x->nb->running.at, true);
    };
    c.drop = [this, its] {
        Doc* const x = its();
        if (!x) return;
        x->nb->waiting.push_front(std::move(x->nb->running));
        x->nb->running = {};
        drop_waiting(*x);
        status_.redraw();
    };
    c.stop = [its] {
        if (const Doc* const x = its()) x->nb->kernel->interrupt();
    };
    c.again = [this, id = d.id, key = c.cell] { debug_again(id, key); };
    c.listen = [this, id = d.id](std::function<void(const Kernel::Event&)> heard) {
        const Doc* const x = docs_.find_doc(id);
        if (!x || !x->nb || !x->nb->kernel) return false;
        x->nb->kernel->listen(std::move(heard));
        return true;
    };
    nb_debug(std::move(c));
}

void NotebookFeature::debug_again(u64 doc, u64 key) {
    Doc* const d = docs_.find_doc(doc);
    if (!d || !d->nb) return;
    if (d->nb->running.key) {  // (it ends first)
        d->nb->debug_again = key;
        return;
    }
    const std::vector<NotebookCell> now = aligned(notebook_cells(d->ed.buf.text(0, d->ed.buf.size())), *d->nb->cells);
    for (size_t k = 0; k < now.size(); ++k)
        if (now[k].key == key) return queue(*d, {k}, true);
}

bool NotebookFeature::has_cells(const Doc& d) {
    if (d.nb) return true;
    if (d.drawn_over() || d.loading || !d.has_own_text() || d.ed.buf.size() > (8u << 20)) return false;
    if (const std::string lang = docs_.doc_language(d); lang != "python" && lang != "matlab" && lang != "julia" && lang != "r") return false;
    const std::vector<CellLines> lines = notebook_cell_lines(d.ed.buf.text(0, d.ed.buf.size()));
    return !lines.empty() && !(lines.size() == 1 && lines[0].head == lines[0].first);
}

void NotebookFeature::code_cells(const Doc& d, std::vector<PinnedCell>* cells, std::vector<Gave>* gave) {
    const std::string text = d.ed.buf.text(0, d.ed.buf.size()), lang = d.nb ? d.nb->lang : docs_.doc_language(d);
    const std::vector<CellLines> lines = notebook_cell_lines(text);
    const std::vector<NotebookCell> now = notebook_cells(text);
    const std::vector<CellMatch> match = d.nb ? notebook_match(now, *d.nb->cells) : std::vector<CellMatch>();
    u32 nth = 0;
    for (size_t k = 0; k < now.size() && k < lines.size(); ++k) {
        if (now[k].kind != "code") continue;
        cells->push_back({lang, now[k].source, ++nth, lines[k].head, lines[k].first, lines[k].end});
        gave->emplace_back();
        if (!d.nb || match[k].at < 0) continue;
        const NotebookCell& c = (*d.nb->cells)[static_cast<size_t>(match[k].at)];
        gave->back() = {c.outputs, c.count, c.busy};
    }
}

bool NotebookFeature::rerun(Doc& d, u64 line) {
    if (d.read_only || d.loading || !runs(d)) return false;
    if (!d.nb && !matlab_begin(d) && !script_begin(d)) return false;
    const std::vector<CellLines> cells = notebook_cell_lines(d.ed.buf.text(0, d.ed.buf.size()));
    for (size_t k = 0; k < cells.size(); ++k)
        if (line >= cells[k].head && line < cells[k].end && cells[k].code) return queue(d, {k}), true;
    return false;
}

bool NotebookFeature::kernels_idle() {
    sync();
    return std::ranges::none_of(docs_.open_docs(), [](const Doc* d) { return busy(*d); });
}

const KernelAsk* NotebookFeature::asks(const Doc& d, u64* line) {
    if (!d.nb || !d.nb->asks || !d.nb->kernel) return nullptr;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    const std::vector<CellLines> lines = notebook_cell_lines(text);
    const std::vector<NotebookCell> now = aligned(notebook_cells(text), *d.nb->cells);
    *line = d.ed.buf.line_count() - 1;  // (its cell has gone: at the end)
    for (size_t k = 0; k < now.size() && k < lines.size(); ++k)
        if (now[k].key == d.nb->asks->key) {
            *line = std::max(lines[k].end, lines[k].head + 1) - 1;
            while (*line > lines[k].head && str_trim(d.ed.buf.text(d.ed.buf.line_start(*line), d.ed.line_end(*line) - d.ed.buf.line_start(*line))).empty()) --*line;  // (the blank lines before the next cell: the box is over them)
        }
    return &*d.nb->asks;
}

void NotebookFeature::answer(Doc& d, const std::string& text, bool end) {
    if (!d.nb || !d.nb->asks || !d.nb->kernel) return;
    d.nb->kernel->answer(d.nb->asks->number, text, end);
    d.nb->asked_ns = now_ns();
    d.nb->asks.reset();
}

bool NotebookFeature::busy(const Doc& d) { return d.nb && (d.nb->running.key || !d.nb->waiting.empty()); }

// Whether its cells may run (said, if not): not those of a folder of notes
// that has not been let.
bool NotebookFeature::runs(const Doc& d) {
    std::string why;
    if (d.ed.path.empty() || workspace_.may_run(full_path(d.ed.path), &why)) return true;
    status_.notify(why, 1);
    return false;
}

// Whether a file's cells are for the Python console (said, if not: an R or
// a Julia file has "# %%" cells too). A text with no name and no language may be.
bool NotebookFeature::console_takes(const Doc& d) {
    const std::string lang = docs_.doc_language(d);
    if (lang == "python" || (lang.empty() && d.ed.path.empty())) return true;
    status_.notify("The Python console runs Python cells only: this file is not Python", 1);
    return false;
}

bool NotebookFeature::script(const Doc& d) { return d.nb && d.nb->script; }

// The cell the cursor is in to the Python console (a Markdown cell's
// text is not code: only the cursor moves), and the cursor to the next
// cell's first line. False: the text has no "# %%" cells.
bool NotebookFeature::run_cell() {
    Doc& d = *docs_.front_doc();
    if (d.term || d.read_only) return false;
    Editor& ed = d.ed;
    const std::string text = ed.buf.text(0, ed.buf.size());
    const std::vector<CellLines> cells = notebook_cell_lines(text);
    if (cells.empty() || (cells.size() == 1 && cells[0].head == cells[0].first)) return false;
    const u64 line = ed.buf.line_of(ed.cursor());
    size_t k = 0;
    while (k + 1 < cells.size() && cells[k + 1].head <= line) ++k;
    const CellLines& c = cells[k];
    if (c.code && c.end > c.first) {
        if (!runs(d)) return true;
        if (!d.nb) matlab_begin(d);  // (a MATLAB script's sections: run in MATLAB)
        if (d.nb) queue(d, {k});  // (a notebook's: in its kernel)
        else if (!console_takes(d)) return true;
        else python_.python_send(ed.buf.text(ed.buf.line_start(c.first), ed.line_end(c.end - 1) - ed.buf.line_start(c.first)));
    }
    if (k + 1 < cells.size()) {
        const u64 next = std::min<u64>(cells[k + 1].first, ed.buf.line_count() - 1);
        if (workspace_.config().modal) docs_.vim_attach();
        ed.move_to(ed.buf.line_start(next), false);
        docs_.cursor_shown();
    }
    status_.redraw();
    return true;
}

// ---------------------------------------------------------------- cell commands

namespace {

// A cell's head line, for its kind.
const char* head_of(std::string_view kind) { return kind == "markdown" ? "# %% [markdown]" : kind == "raw" ? "# %% [raw]" : "# %%"; }

// A cell's lines turned to another kind: a Markdown cell's lines are
// comments in the script (each "# "); a code or raw cell's are as they are.
std::string rekind(std::string_view body, bool from_md, bool to_md) {
    std::string out;
    for (size_t at = 0; at < body.size();) {
        size_t nl = body.find('\n', at);
        if (nl == std::string_view::npos) nl = body.size();
        std::string_view l = body.substr(at, nl - at);
        at = nl + 1;
        if (from_md) {
            if (l.starts_with("# ")) l.remove_prefix(2);
            else if (l.starts_with("#")) l.remove_prefix(1);
        }
        if (to_md) out += l.empty() ? "#" : "# ";
        out += l;
        out += '\n';
    }
    return out;
}

}  // namespace

bool NotebookFeature::cell(CellOp op) {
    Doc& d = *docs_.front_doc();
    if (d.term || d.read_only || d.loading) return false;
    Editor& ed = d.ed;
    if (!d.nb && (op == CellOp::kRunStay || op == CellOp::kRunAbove || op == CellOp::kRunBelow || op == CellOp::kRunInsert)) matlab_begin(d);  // (a MATLAB script's sections: in MATLAB)
    const bool matlab = d.nb ? d.nb->lang == "matlab" : docs_.doc_language(d) == "matlab";
    const std::string head = matlab ? "%%" : "# %%";  // (a new cell's head)
    auto cells_now = [&] { return notebook_cell_lines(ed.buf.text(0, ed.buf.size())); };
    std::vector<CellLines> cells = cells_now();
    if (cells.empty() || (cells.size() == 1 && cells[0].head == cells[0].first)) {
        status_.notify("The file has no # %% cells");
        return false;
    }
    const u64 line = ed.buf.line_of(ed.cursor());
    size_t k = 0;
    while (k + 1 < cells.size() && cells[k + 1].head <= line) ++k;
    const u64 lines = ed.buf.line_count();
    auto start = [&](u64 l) { return l >= lines ? ed.buf.size() : ed.buf.line_start(l); };
    auto go = [&](u64 l) {
        if (workspace_.config().modal) docs_.vim_attach();
        ed.move_to(start(std::min<u64>(l, ed.buf.line_count() - 1)), false);
        docs_.cursor_shown();
        status_.redraw();
    };
    auto kind_of = [&](size_t i) {
        if (cells[i].head == cells[i].first) return std::string("code");
        const std::string h = ed.buf.text(start(cells[i].head), ed.line_end(cells[i].head) - start(cells[i].head));
        return std::string(h.find("[markdown]") != std::string::npos || h.find("[md]") != std::string::npos ? "markdown" : h.find("[raw]") != std::string::npos ? "raw" : "code");
    };
    // (Text before the first "# %%" is a cell without a head: given one
    // before it is moved or another put above it.)
    auto headed = [&] {
        if (cells[0].head != cells[0].first) return;
        ed.replace(0, 0, head + "\n");
        cells = cells_now();
    };
    // A cell's text, its head to its last line, ending in a newline.
    auto text_of = [&](size_t i) {
        std::string t = ed.buf.text(start(cells[i].head), start(cells[i].end) - start(cells[i].head));
        if (t.empty() || t.back() != '\n') t += '\n';
        return t;
    };
    const auto run = [&](std::vector<size_t> which) {
        if (d.nb) return queue(d, which);
        if (!runs(d) || !console_takes(d)) return;
        for (const size_t i : which)  // (another script's: in the Python console)
            if (cells[i].code && cells[i].end > cells[i].first && kind_of(i) == "code") python_.python_send(ed.buf.text(start(cells[i].first), ed.line_end(cells[i].end - 1) - start(cells[i].first)));
    };
    switch (op) {
        case CellOp::kRunStay:
            run({k});
            status_.redraw();
            return true;
        case CellOp::kRunAbove: {
            std::vector<size_t> which;
            for (size_t i = 0; i < k; ++i) which.push_back(i);
            run(which);
            status_.redraw();
            return true;
        }
        case CellOp::kRunBelow: {
            std::vector<size_t> which;
            for (size_t i = k; i < cells.size(); ++i) which.push_back(i);
            run(which);
            status_.redraw();
            return true;
        }
        case CellOp::kNext:
            if (k + 1 < cells.size()) go(cells[k + 1].first);
            return true;
        case CellOp::kPrevious:
            if (k > 0) go(cells[k - 1].first);
            return true;
        case CellOp::kBrowser: {  // the cell's outputs as a page, in the browser (what blit cannot draw: scripts, widgets' own pages, a plot made to be moved)
            Doc* nd = notebooks_.nb_of(d);
            if (!nd || nd != &d) return status_.notify("Not a notebook"), false;
            const std::vector<NotebookCell> model = aligned(notebook_cells(ed.buf.text(0, ed.buf.size())), *d.nb->cells);
            outputs_page(d, k, k < model.size() ? model[k].outputs : nullptr);
            return true;
        }
        case CellOp::kClear:
        case CellOp::kClearAll: {
            Doc* nd = notebooks_.nb_of(d);
            if (!nd || nd != &d) return status_.notify("Not a notebook"), false;
            NotebookTab& nb = *d.nb;
            const std::vector<NotebookCell> now = notebook_cells(ed.buf.text(0, ed.buf.size()));
            std::vector<NotebookCell> model = aligned(now, *nb.cells);
            for (size_t i = 0; i < model.size(); ++i)
                if ((op == CellOp::kClearAll || i == k) && model[i].kind == "code" && !model[i].busy) {
                    model[i].source = now[i].source;
                    notebook_set_outputs(&model[i], "[]", -1);
                }
            nb.cells = std::make_shared<const std::vector<NotebookCell>>(std::move(model));
            nb.gen = ++models;
            ed.mark_saved_at(~0ull);
            status_.redraw();
            return true;
        }
        default: break;
    }
    // The rest change the text: one step to undo, the cursor back where it was.
    ed.begin_group(ed.cursor());
    switch (op) {
        case CellOp::kRunInsert:
        case CellOp::kInsertBelow: {
            if (op == CellOp::kRunInsert) run({k});
            headed();
            if (k + 1 < cells.size()) {
                const u64 at = start(cells[k + 1].head);
                ed.replace(at, at, head + "\n\n\n");
                go(cells[k + 1].head + 1);
            } else {
                const std::string text = ed.buf.text(0, ed.buf.size());
                const std::string add = std::string(text.empty() || text.back() == '\n' ? "" : "\n") + (text.ends_with("\n\n") ? "" : "\n") + head + "\n";
                ed.replace(ed.buf.size(), ed.buf.size(), add);
                ed.replace(ed.buf.size(), ed.buf.size(), "\n");
                go(ed.buf.line_count() - 2);
            }
            break;
        }
        case CellOp::kInsertAbove: {
            headed();
            const u64 at = start(cells[k].head);
            ed.replace(at, at, head + "\n\n\n");
            go(cells[k].head + 1);
            break;
        }
        case CellOp::kDelete: {
            if (cells.size() == 1) {  // (the last cell left: emptied)
                ed.replace(start(cells[0].first), start(cells[0].end), "");
                break;
            }
            const u64 from = k + 1 < cells.size() ? start(cells[k].head) : start(cells[k - 1].end);
            const u64 to = k + 1 < cells.size() ? start(cells[k + 1].head) : ed.buf.size();
            input_.clip_set(ed.buf.text(start(cells[k].head), start(cells[k].end) - start(cells[k].head)));  // (as Jupyter's cut)
            ed.replace(from, to, k + 1 < cells.size() ? "" : "\n");
            cells = cells_now();
            go(cells[std::min(k, cells.size() - 1)].first);
            break;
        }
        case CellOp::kMoveUp:
        case CellOp::kMoveDown: {
            const size_t a = op == CellOp::kMoveUp ? k - 1 : k, b = a + 1;
            if ((op == CellOp::kMoveUp && k == 0) || b >= cells.size()) break;
            headed();
            const u64 cur = ed.buf.line_of(ed.cursor()), col = ed.cursor() - start(cur), line_in = cur - cells[k].head;
            const std::string ta = text_of(a), tb = text_of(b);
            const std::string gap = ed.buf.text(start(cells[a].end), start(cells[b].head) - start(cells[a].end));
            const u64 from = start(cells[a].head), to = start(cells[b].end);
            ed.replace(from, to, tb + (gap.empty() ? "\n" : gap) + ta);
            cells = cells_now();
            const size_t now_at = op == CellOp::kMoveUp ? a : b;
            const u64 l = std::min<u64>(cells[now_at].head + line_in, ed.buf.line_count() - 1);
            if (workspace_.config().modal) docs_.vim_attach();
            ed.move_to(std::min(start(l) + col, ed.line_end(l)), false);
            docs_.cursor_shown();
            status_.redraw();
            break;
        }
        case CellOp::kSplit: {
            const std::string kind = kind_of(k);
            const u64 at = ed.cursor();
            if (line < cells[k].first) break;  // (on its head: nothing to split)
            ed.replace(at, at, std::string("\n\n") + (matlab ? head.c_str() : head_of(kind)) + "\n" + (kind == "markdown" && at != start(line) ? "# " : ""));
            go(ed.buf.line_of(at) + 3);
            break;
        }
        case CellOp::kMerge: {
            if (k + 1 >= cells.size()) break;
            const bool md = kind_of(k) == "markdown", next_md = kind_of(k + 1) == "markdown";
            const std::string body = ed.buf.text(start(cells[k + 1].first), start(cells[k + 1].end) - start(cells[k + 1].first));
            const u64 to = start(cells[k + 1].end);
            ed.replace(start(cells[k].end), to, md == next_md ? body : rekind(body, next_md, md));
            break;
        }
        case CellOp::kCode:
        case CellOp::kMarkdown: {
            const std::string kind = op == CellOp::kCode ? "code" : "markdown", was = kind_of(k);
            if (kind == was) break;
            headed();
            const std::string body = ed.buf.text(start(cells[k].first), start(cells[k].end) - start(cells[k].first));
            ed.replace(start(cells[k].head), start(cells[k].end), std::string(head_of(kind)) + "\n" + rekind(body, was == "markdown", kind == "markdown"));
            break;
        }
        default: break;
    }
    ed.end_group();
    status_.redraw();
    return true;
}

std::string NotebookFeature::live_outputs(const std::string& folder, const std::string& python, const std::string& outputs, std::stop_token stop, std::vector<std::string>* notes, std::string* why) {
    const std::string dir = cache_dir() + "/outputs";
    std::string out, at = dir, in_there = dir;  // (its folder as blit names it, and as it is named there)
    if (std::string host, there; split_remote(folder, &host, &there)) {
        const std::shared_ptr<Remote> r = Remote::get(host);
        if (!r || !r->wait_ready(kRemoteWaitMs)) return *why = "not connected to " + host, "";
        in_there = r->cache() + "/outputs", at = remote_prefix(host) + in_there;
        if (!r->make_dir(in_there, true, why) && !why->empty()) return {};
    }
    const std::string in = "/web-" + std::to_string(::getpid()) + ".json";
    if (!fs_mkdirs(dir, why) || !fs_write(at + "/blit_web.py", web_plots_module(), why) || !fs_write(at + in, outputs, why)) return {};
    fs_run(folder, python + " " + sh_word(in_there + "/blit_web.py") + " " + sh_word(in_there + in), &out, 120'000, stop);
    json::Doc got;
    const size_t from = out.rfind(kWebPlotsMark);  // (after what a login shell may say)
    std::string live;
    if (from != std::string::npos && got.parse(out.substr(from + kWebPlotsMark.size())) && got.root()["outputs"].is_array()) {
        for (const json::Value n : got.root()["notes"]) notes->emplace_back(n.str());
        json::dump(live, got.root()["outputs"]);
    } else {
        notes->emplace_back("The project's Python (" + python + ") could not make the plot's page");
    }
    return live;
}

bool NotebookFeature::page_of(Doc& d, NotebookPage* out) {
    if (!has_cells(d)) return false;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    out->lang = d.nb ? d.nb->lang : docs_.doc_language(d);
    out->cells = notebook_cells(text);
    if (!d.nb) return true;
    if (d.nb->running.key && d.nb->started) put_running(d, true);  // (all it has given so far)
    const std::vector<CellMatch> match = notebook_match(out->cells, *d.nb->cells);
    for (size_t k = 0; k < out->cells.size(); ++k)
        if (match[k].at >= 0) {
            const NotebookCell& had = (*d.nb->cells)[static_cast<size_t>(match[k].at)];
            out->cells[k].outputs = had.outputs, out->cells[k].count = had.count;
        }
    if (!d.nb->script) out->attachments = notebook_attachments(d.nb->original, out->cells);
    out->widgets = d.nb->widgets;
    return true;
}

void NotebookFeature::with_python(const Doc& d, std::function<void(const std::string& folder, const std::string& python)> then) {
    const std::string folder = nb_folder(d, workspace_.default_workdir());
    if (const std::optional<PyFound> py = python_.python_known(folder)) return then(folder, py->command);
    status_.notify("Looking for the project's Python\xE2\x80\xA6");
    python_.python_when(folder, [this, folder, then = std::move(then)] {
        if (const std::optional<PyFound> py = python_.python_known(folder)) then(folder, py->command);
    });
}

// A cell's outputs as a page in the browser, from a file here. Those with a
// plot of Plotly's, Bokeh's or Altair's are first made live by the project's
// Python, which has their JavaScript (blit_web.py: webplots.hpp), where the
// notebook is: nothing is fetched to draw one.
void NotebookFeature::outputs_page(const Doc& d, size_t cell, std::shared_ptr<const std::string> outputs) {
    const std::string name = d.ed.path.empty() ? std::string("notebook") : d.ed.path.substr(d.ed.path.find_last_of("/\\") + 1);
    std::string stem = name.substr(0, name.rfind('.'));
    for (char& c : stem)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '_';
    const std::string dir = cache_dir() + "/outputs", number = std::to_string(cell + 1);
    const std::string file = dir + "/" + stem + "-cell" + number + ".html", title = name + ", cell " + number;
    if (!outputs || !web_plots_in(*outputs)) {
        const std::string page = outputs ? notebook_outputs_html(*outputs, title) : std::string();
        if (page.empty()) return status_.notify("The cell has no outputs");
        std::string why;
        if (!fs_mkdirs(dir, &why) || !fs_write(file, page, &why)) return status_.notify("Could not write " + file + ": " + why, 1);
        panels_.open_url(file_uri(file));
        return status_.notify("The cell's outputs, in the browser: " + file);
    }
    const std::string folder = nb_folder(d, workspace_.default_workdir());
    const std::optional<PyFound> py = python_.python_known(folder);
    if (!py) {
        status_.notify("Looking for the project's Python\xE2\x80\xA6");
        const u64 id = d.id;
        return python_.python_when(folder, [this, id, cell, outputs] {
            if (const Doc* nd = docs_.find_doc(id)) outputs_page(*nd, cell, outputs);
        });
    }
    static constexpr const char* kMaking = "Making the plot's page\xE2\x80\xA6";
    status_.notify(kMaking);
    tasks_.job([this, folder, python = py->command, outputs, dir, file, title](std::stop_token stop) -> std::function<void()> {
        std::string why, page;
        std::vector<std::string> notes;
        if (fs_mkdirs(dir, &why)) {
            if (const std::string live = live_outputs(folder, python, *outputs, stop, &notes, &why); !live.empty()) page = notebook_outputs_html(live, title);
        }
        if (why.empty()) {
            if (page.empty()) page = notebook_outputs_html(*outputs, title);
            (void)fs_write(file, page, &why);
        }
        return [this, why, notes, file] {
            status_.unnotify(kMaking);
            if (!why.empty()) return status_.notify("Could not make the plot's page: " + why, 1);
            panels_.open_url(file_uri(file));
            if (!notes.empty()) status_.notify(notes.front(), 1);
            else status_.notify("The cell's outputs, in the browser: " + file);
        };
    });
}

// A place a traceback in a notebook's output names (nbview.cpp's links):
// a file's line (relative: from the notebook's folder), or a line of the
// cell that ran with that count.
void NotebookFeature::trace_go(u64 source, const std::string& link) {
    Doc* d = docs_.find_doc(source);
    if (!d) return;
    const size_t colon = link.rfind(':');
    const u32 n = static_cast<u32>(std::strtoul(link.c_str() + colon + 1, nullptr, 10));
    if (link.starts_with("trace:")) {
        std::string path = link.substr(6, colon - 6);
        if (path.starts_with("~/")) {
            path = from_tilde(path);
        } else if (!path.starts_with('/')) {
            path = nb_folder(*d, workspace_.default_workdir()) + "/" + path;
        } else if (std::string host, there; split_remote(d->ed.path, &host, &there)) {
            path = remote_prefix(host) + path;  // (another machine's notebook: its kernel's files are there)
        }
        docs_.go_to(path, n, 0);
        return;
    }
    if (!d->nb) return;
    const i64 count = std::strtoll(link.c_str() + 5, nullptr, 10);
    const std::vector<CellLines> lines = notebook_cell_lines(d->ed.buf.text(0, d->ed.buf.size()));
    const std::vector<NotebookCell> model = aligned(notebook_cells(d->ed.buf.text(0, d->ed.buf.size())), *d->nb->cells);
    for (size_t i = 0; i < model.size() && i < lines.size(); ++i) {
        if (model[i].count != count || model[i].kind != "code") continue;
        docs_.show_doc(d->id);
        Editor& ed = d->ed;
        const u64 line = std::min<u64>(lines[i].first + (n ? n - 1 : 0), ed.buf.line_count() - 1);
        if (workspace_.config().modal) docs_.vim_attach();
        ed.move_to(ed.buf.line_start(line), false);
        docs_.cursor_shown();
        status_.redraw();
        return;
    }
    status_.notify("No cell ran as [" + std::to_string(count) + "] here");
}

// ---------------------------------------------------------------- kernel completion

bool NotebookFeature::kernel_up() { return docs_.front_doc()->nb && idle_kernel(); }

Kernel* NotebookFeature::idle_kernel() {
    const Doc* const d = notebooks_.nb_of(*docs_.front_doc());
    return d && d->nb->kernel && !d->nb->kernel->ended() && d->nb->kernel->pid() > 0 && !d->nb->running.key && d->nb->waiting.empty() ? d->nb->kernel.get() : nullptr;
}

// Completion in a notebook whose kernel is running and idle: it is asked
// too, with the cell's text and where the cursor is in it (the answer
// comes as a kValue event: nb_complete_answer).
void NotebookFeature::complete_ask(u64 anchor) {
    if (!kernel_up()) return;
    Doc& d = *docs_.front_doc();
    Editor& ed = d.ed;
    const u64 cur = ed.cursor(), line = ed.buf.line_of(cur);
    const std::vector<CellLines> cells = notebook_cell_lines(ed.buf.text(0, ed.buf.size()));
    for (const CellLines& c : cells) {
        if (line < c.first || line >= std::max(c.end, c.first + 1) || !c.code) continue;
        const u64 from = ed.buf.line_start(c.first), to = c.end > c.first ? ed.line_end(c.end - 1) : ed.line_end(c.first);
        NotebookTab& nb = *d.nb;
        nb.complete = {++nb.keys, from, anchor, cur};
        ++nb.values_due;  // (an answer to come: nbwait waits for it)
        const std::string code = ed.buf.text(from, std::max(to, cur) - from);
        nb.kernel->complete(nb.complete.id, code, static_cast<u32>(utf8_count(std::string_view(code).substr(0, cur - from))));  // (a kernel counts characters)
        return;
    }
}

void NotebookFeature::complete_answer(Doc& d, const std::string& text) {
    NotebookTab& nb = *d.nb;
    json::Doc doc;
    if (!doc.parse(text)) return;
    const json::Value v = doc.root();
    if (static_cast<u64>(v["id"].integer()) != nb.complete.id || docs_.front_doc() != &d) return;
    Editor& ed = d.ed;
    const u64 cur = ed.cursor();
    if (cur < nb.complete.anchor || ed.buf.line_of(cur) != ed.buf.line_of(nb.complete.cursor)) return;
    const std::string typed = ed.buf.text(nb.complete.anchor, std::min(cur, nb.complete.cursor) - nb.complete.anchor);
    const std::string above = ed.buf.text(nb.complete.from, cur - nb.complete.from);  // (its cell, to the cursor)
    std::vector<CompletionItem> items;
    for (const json::Value it : v["items"]) {
        CompletionItem c;
        const u64 start = nb.complete.from + utf8_bytes(above, static_cast<size_t>(std::max<i64>(0, it.at(0).integer())));
        c.label = c.insert = std::string(it.at(1).str());
        if (c.label.empty()) continue;
        const std::string_view type = it.at(2).str();
        c.detail = type.empty() ? std::string("kernel") : "kernel \xC2\xB7 " + std::string(type);
        c.kind = type == "function" ? 3 : type == "class" ? 7 : type == "module" ? 9 : type == "keyword" ? 14 : type == "path" ? 17 : type == "property" ? 10 : type == "param" ? 5 : 6;
        // (What is typed is matched against the part of it after where the word begins:
        // a completion of "df.co" is "df.columns", the word "co".)
        c.filter = c.label;
        if (start < nb.complete.anchor && start <= cur) {
            const std::string before = ed.buf.text(start, nb.complete.anchor - start);
            if (!c.label.starts_with(before)) continue;
            c.filter = c.label.substr(before.size());
            c.label = c.filter;
            c.replace_from = start;
        } else if (start > nb.complete.anchor) {
            continue;
        }
        if (!typed.empty() && c.filter.empty()) continue;
        items.push_back(std::move(c));
    }
    notebooks_.comp_kernel(nb.complete.anchor, std::move(items));
}

// For the tests: each cell's kind and first line ("code:x = 1"), the one
// with the cursor starred.
std::string NotebookFeature::cell_dump() {
    Editor& ed = docs_.front_doc()->ed;
    const std::string text = ed.buf.text(0, ed.buf.size());
    const std::vector<CellLines> cells = notebook_cell_lines(text);
    const std::vector<NotebookCell> now = notebook_cells(text);
    const u64 line = ed.buf.line_of(ed.cursor());
    std::string out;
    for (size_t i = 0; i < cells.size() && i < now.size(); ++i) {
        const bool here = line >= cells[i].head && (i + 1 == cells.size() || line < cells[i + 1].head);
        const std::string first = now[i].source.substr(0, now[i].source.find('\n'));
        out += (out.empty() ? "" : " | ") + std::string(here ? "*" : "") + now[i].kind + ":" + first;
    }
    return out;
}

// "Show the value at the cursor" in a notebook: the expression chosen (else
// the name under the cursor, with its dots) worked out in its kernel, once
// the cells before it have run, as a table (a DataFrame, an array, a list
// of rows...), which opens in the table view, to scroll, sort and filter.
// As a picture: an array of rows, columns and up to four channels (channels
// first, as torch has them, too) written as a .npy and opened in the
// inspector (inspect.hpp).
// The expression chosen, else the name under the cursor with its dots
// (a.b.c), for "Show the value at the cursor" and its picture.
std::string NotebookFeature::expr_at_cursor() {
    Editor& ed = docs_.front_doc()->ed;
    std::string expr;
    if (ed.has_selection()) {
        expr = ed.buf.text(ed.sel_min(), ed.sel_max() - ed.sel_min());
    } else {
        const u64 at = ed.cursor(), line = ed.buf.line_of(at), start = ed.buf.line_start(line);
        const std::string text = ed.buf.text(start, ed.line_end(line) - start);
        auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || static_cast<unsigned char>(c) >= 0x80; };  // (a letter of any alphabet, as Python's names have)
        size_t a = static_cast<size_t>(at - start), b = a;
        while (a > 0 && part(text[a - 1])) --a;
        while (b < text.size() && part(text[b])) ++b;
        expr = text.substr(a, b - a);
        while (!expr.empty() && expr.back() == '.') expr.pop_back();
    }
    while (!expr.empty() && (expr.back() == ' ' || expr.back() == '\n')) expr.pop_back();
    return expr;
}

void NotebookFeature::value_at_cursor(bool picture) {
    Doc& d = *docs_.front_doc();
    if ((d.nb && d.nb->lang == "matlab") || (!d.nb && docs_.doc_language(d) == "matlab")) {  // (MATLAB's own: in its workspace)
        if (picture) return status_.notify("Not for MATLAB: show the value as a table, or imagesc it", 1);
        const std::string expr = expr_at_cursor();
        return expr.empty() ? status_.notify("No name at the cursor", 1) : matlab_.matlab_value(expr);
    }
    if (!d.nb) return status_.notify(picture ? "Not a notebook or a note, and no Python program paused in the debugger" : "Not a notebook or a note", 1);
    NotebookTab& nb = *d.nb;
    if (const std::string text = d.ed.buf.text(0, d.ed.buf.size()); text.find("%%sql") != std::string::npos) {  // (in a SQL cell: the rows it gave)
        const std::vector<CellLines> lines = notebook_cell_lines(text);
        const std::vector<NotebookCell> now = notebook_cells(text);
        const u64 line = d.ed.buf.line_of(d.ed.cursor());
        size_t here = 0;
        while (here + 1 < std::min(lines.size(), now.size()) && line >= lines[here + 1].head) ++here;
        if (here < now.size() && is_sql_magic(now[here].source)) {
            const std::vector<CellMatch> match = notebook_match(now, *nb.cells);
            if (const auto of = match[here].at < 0 ? nb.database_rows.end() : nb.database_rows.find((*nb.cells)[static_cast<size_t>(match[here].at)].key); of != nb.database_rows.end()) {
                of->second.tab = database_rows(of->second.tab, of->second.title, of->second.rows);
                return;
            }
            const auto rows = match[here].at < 0 ? nb.rows.end() : nb.rows.find((*nb.cells)[static_cast<size_t>(match[here].at)].key);
            if (rows != nb.rows.end()) {
                const auto& [path, name] = rows->second;
                if (rows_shown(d.ed.path, path, name) || !nb.kernel) return;
                nb.kernel->value_of(++nb.values, name, path);
                ++nb.values_due;
                return;
            }
            if (!d.ed.has_selection()) return status_.notify("Run the SQL cell first: its rows are shown then", 1);
        }
    }
    const std::string expr = expr_at_cursor();
    if (expr.empty()) return status_.notify("No name at the cursor", 1);
    if (!nb.kernel && !start(d)) return;
    if (picture) nb.kernel->picture(++nb.values, expr, nb.kernel->remote() ? kPictureFit : 0);
    else nb.kernel->value(++nb.values, expr);
    ++nb.values_due;
    status_.notify("Working out " + expr + "\xE2\x80\xA6");
}

// "Show the notebook's variables": what its kernel has, each with its type,
// shape and the start of its value, in a table; asked again after each
// cell runs while the tab is open. Enter on one: its value, as "Show the
// value at the cursor" shows it.
void NotebookFeature::variables() {
    Doc& d = *docs_.front_doc();
    if ((d.nb && d.nb->lang == "matlab") || (!d.nb && docs_.doc_language(d) == "matlab")) return matlab_.matlab_workspace();
    if (!d.nb) return status_.notify("Not a notebook", 1);
    NotebookTab& nb = *d.nb;
    if (!nb.kernel && !start(d)) return;
    nb.kernel->variables(++nb.values);
    ++nb.values_due;
    if (Doc* there = nb.vars_doc ? docs_.find_doc(nb.vars_doc) : nullptr; there && there->table) {  // (open already: to the front)
        if (layout_.tab_split(nb.vars_doc) == input_.keys_split()) layout_.tab_shown_there(nb.vars_doc);
    } else {
        nb.vars_doc = 0;
    }
}

void NotebookFeature::variables_shown(Doc& d, const std::string& json_line) {
    const u64 of = d.id;
    auto enter = [this, of](const std::string& var) {  // (its value)
        Doc* nd = docs_.find_doc(of);
        if (!nd || !nd->nb || !nd->nb->kernel || nd->nb->kernel->ended()) return status_.notify("The kernel has stopped", 1);
        NotebookTab& nb = *nd->nb;
        nb.kernel->value(++nb.values, var);
        ++nb.values_due;
        status_.notify("Working out " + var + "\xE2\x80\xA6");
    };
    NotebookTab* nb = d.nb.get();
    nb->vars_doc = variables_shown(d.ed.path.empty() ? d.title : d.ed.path.substr(d.ed.path.find_last_of("/\\") + 1), json_line, nb->vars_doc, std::move(enter));
}

u64 NotebookFeature::variables_shown(const std::string& of, const std::string& json_line, u64 tab, std::function<void(const std::string&)> enter) {
    json::Doc doc;
    if (!doc.parse(json_line)) return tab;
    const json::Value v = doc.root();
    const std::string name = "Variables: " + of + " (" + std::to_string(v["count"].integer()) + ")";
    auto make = [csv = std::string(v["csv"].str())](std::stop_token stop, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> {
        return CsvSource::from_bytes(csv, "variables.csv", stop, {}, why, ',');
    };
    if (const Doc* there = tab ? docs_.find_doc(tab) : nullptr; there && there->table) return views_.open_table_in(there->id, name, std::move(make), std::move(enter)), there->id;
    views_.open_table(name, std::move(make), std::move(enter));
    return docs_.front_doc()->id;
}

// "Show each cell's time and memory": a table of the cells that have run, in
// a tab made again after each run; Enter goes to the cell.
void NotebookFeature::costs() {
    Doc* const d = notebooks_.nb_of(*docs_.front_doc());
    if (!d) return status_.notify("Not a notebook, nor a file whose cells run in a kernel", 1);
    costs_shown(*d, true);
}
void NotebookFeature::costs_shown(Doc& d, bool asked) {
    NotebookTab& nb = *d.nb;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    const std::vector<CellLines> lines = notebook_cell_lines(text);
    const std::vector<NotebookCell> now = notebook_cells(text);
    const std::vector<CellMatch> match = notebook_match(now, *nb.cells);
    std::vector<CellCostRow> rows;
    for (size_t i = 0; i < now.size() && i < lines.size(); ++i) {
        if (match[i].at < 0) continue;
        const auto it = nb.costs.find((*nb.cells)[static_cast<size_t>(match[i].at)].key);
        if (it != nb.costs.end()) rows.push_back({lines[i].first + 1, cell_said(now[i].source), it->second});
    }
    nb.costs_doc = costs_shown(d, rows, nb.costs_doc, asked);
}
u64 NotebookFeature::costs_shown(const Doc& d, const std::vector<CellCostRow>& rows, u64 tab, bool asked) {
    Doc* const there = tab ? docs_.find_doc(tab) : nullptr;
    const bool open = there && there->table;
    if (!open && !asked) return 0;
    if (rows.empty()) return status_.notify("No cell has run yet"), tab;
    const std::string name = "Cells: " + (d.ed.path.empty() ? d.title : d.ed.path.substr(d.ed.path.find_last_of("/\\") + 1));
    auto make = [csv = cell_costs_csv(rows)](std::stop_token stop, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> {
        return CsvSource::from_bytes(csv, "cells.csv", stop, {}, why, ',');
    };
    auto enter = [this, of = d.id](const std::string& line) {
        Doc* const to = docs_.find_doc(of);
        if (!to) return status_.notify("Its file is not open any more", 1);
        docs_.show_doc(of);
        const u64 at = std::min<u64>(std::max(std::strtoull(line.c_str(), nullptr, 10), 1ull) - 1, to->ed.buf.line_count() - 1);
        to->ed.move_to(to->ed.buf.line_start(at), false);
        docs_.cursor_shown();
        status_.redraw();
    };
    if (open) {
        views_.open_table_in(there->id, name, std::move(make), std::move(enter));
        if (asked && layout_.tab_split(tab) == input_.keys_split()) layout_.tab_shown_there(tab);
        return tab;
    }
    views_.open_table(name, std::move(make), std::move(enter));
    return docs_.front_doc()->id;
}

// K in a notebook whose kernel is running: the documentation of the value
// the name has there (pydoc's, from the kernel). False with no kernel.
bool NotebookFeature::help_value(Doc& d, const std::string& expr) {
    if (!d.nb || !d.nb->kernel || d.nb->kernel->ended()) return false;
    NotebookTab& nb = *d.nb;
    nb.kernel->doc(++nb.values, expr);
    ++nb.values_due;
    status_.notify("Working out " + expr + "\xE2\x80\xA6");
    return true;
}

// Its answer: the table's file opened in the table view (on the kernel's
// machine), named by the expression; else what went wrong, said.
void NotebookFeature::value_shown(Doc& d, const std::string& json_line) {
    KernelValues from;
    from.path = d.ed.path;
    if (d.nb->kernel) from.ask = d.nb->kernel->asker();
    from.parts = &d.nb->parts;
    from.fetch = [this, doc_id = d.id](u64 of, int y0, int y1, int x0, int x1, int step, InspectRemote::Done done) {
        Doc* nd = docs_.find_doc(doc_id);
        if (!nd || !nd->nb || !nd->nb->kernel || nd->nb->kernel->ended()) return done({}, "the kernel has stopped");
        NotebookTab& nb = *nd->nb;
        nb.kernel->picture_part(++nb.values, of, y0, y1, x0, x1, step);
        nb.parts[nb.values] = std::move(done);
        ++nb.values_due;
    };
    value_shown(from, json_line);
}

void NotebookFeature::value_shown(const KernelValues& from, const std::string& json_line) {
    json::Doc doc;
    if (!doc.parse(json_line)) return;
    const json::Value v = doc.root();
    const std::string expr(v["expr"].str());
    if (v["part"].boolean()) {  // (a part of a remote kernel's array: to the inspector that asked)
        const auto it = from.parts->find(static_cast<u64>(v["id"].integer()));
        if (it == from.parts->end()) return;
        const InspectRemote::Done done = std::move(it->second);
        from.parts->erase(it);
        std::string path(v["path"].str());
        if (std::string host, there; split_remote(from.path, &host, &there)) path = remote_prefix(host) + path;
        done(v["ok"].boolean() ? path : std::string(), std::string(v["error"].str()));
        status_.redraw();
        return;
    }
    status_.unnotify("Working out " + expr + "\xE2\x80\xA6");
    if (!v["ok"].boolean()) return status_.notify(expr + ": " + std::string(v["error"].str()), 1);
    if (v["doc"].boolean()) return panels_.open_page(expr, docs_man_text(v["text"].str()));  // (K: its documentation, from the kernel)
    if (v["grid"].exists() && from.ask) {  // (a DataFrame: kept in the kernel, its rows asked for as they come on show)
        std::vector<TableColumn> cols;
        for (const json::Value c : v["columns"]) {
            TableColumn tc;
            tc.name = std::string(c.at(0).str());
            tc.type = c.at(1).str() == "int" ? ColType::kInt : c.at(1).str() == "float" ? ColType::kFloat : ColType::kText;
            cols.push_back(std::move(tc));
        }
        const u64 rows = static_cast<u64>(v["rows"].integer());
        const u64 grid = static_cast<u64>(v["grid"].integer());
        const Kernel::Ask ask = from.ask;
        views_.open_table("Value: " + expr + " (" + std::to_string(rows) + (rows == 1 ? " row)" : " rows)"),
                          [ask, grid, cols, rows](std::stop_token stop, std::function<void()> told, std::string*) -> std::unique_ptr<TableSource> {
                              return std::make_unique<KernelTable>(ask, grid, cols, rows, std::move(told), stop);
                          },
                          {});
        return;
    }
    std::string path(v["path"].str());
    if (std::string host, there; split_remote(from.path, &host, &there)) path = remote_prefix(host) + path;
    if (v["picture"].boolean() && v["step"].integer() > 1) {  // (a remote kernel's, larger than kPictureFit: its overview, and its parts as they come on show)
        InspectRemote r;
        const json::Value shape = v["shape"];
        r.h = static_cast<int>(shape.at(0).integer()), r.w = static_cast<int>(shape.at(1).integer());
        r.channels = shape.size() > 2 ? static_cast<int>(shape.at(2).integer()) : 1;
        r.lo = static_cast<float>(v["lo"].number()), r.hi = static_cast<float>(v["hi"].number());
        r.step = static_cast<int>(v["step"].integer());
        const u64 of = static_cast<u64>(v["id"].integer());
        r.fetch = [of, fetch = from.fetch](int y0, int y1, int x0, int x1, int step, InspectRemote::Done done) { fetch(of, y0, y1, x0, x1, step, std::move(done)); };
        if (!views_.picture_open_remote(path, std::move(r))) return tasks_.forget_made(path);
    } else if (!docs_.open_file(path.c_str())) {
        return tasks_.forget_made(path);
    }
    docs_.front_doc()->made_file = path;
    if (v["picture"].boolean()) {  // (an array as a picture: its .npy in the inspector)
        std::string shape;
        for (const json::Value n : v["shape"]) shape += (shape.empty() ? "" : " × ") + std::to_string(n.integer());
        docs_.front_doc()->title = "Picture: " + expr + " (" + shape + ")";
        status_.redraw();
        return;
    }
    const i64 rows = v["rows"].integer();
    docs_.front_doc()->title = "Value: " + expr + " (" + std::to_string(rows) + (v["cut"].boolean() ? "+" : "") + (rows == 1 ? " row)" : " rows)");
    status_.redraw();
}

bool NotebookFeature::rows_shown(const std::string& of, const std::string& path, const std::string& title) {
    if (is_remote(of)) return false;
    views_.open_table(title,
                      [path](std::stop_token, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> {
                          auto t = ArrowTable::open_file(path, why);
                          if (!t && fs_kind(path) == 0) *why = "the rows went with their kernel: run the cell again";
                          return t;
                      },
                      {});
    return true;
}

// Shift+Return in a notebook: its cell run.
// Ctrl+Return (Cmd+Return on a Mac too), as in Jupyter: run, and stay.
bool NotebookFeature::key(const SDL_KeyboardEvent& k) {
    // (Escape, with nothing selected and not in Vim's keys: to the view, in
    // Jupyter's command mode, where it is open.)
    if (k.key == SDLK_ESCAPE && !workspace_.config().modal && docs_.front_doc()->nb && !input_.keys_taken_elsewhere() && !docs_.front_doc()->ed.has_selection() &&
        !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)))
        return notebooks_.nb_command_mode();
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    if ((!docs_.front_doc()->nb && !matlab_here(*docs_.front_doc())) || input_.keys_taken_elsewhere()) return false;
    if (workspace_.config().modal && input_.vim_command_line()) return false;
    const SDL_Keymod mods = k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT);
    if (mods && !(mods & ~SDL_KMOD_CTRL)) return cell(CellOp::kRunStay);
    if (mods && !(mods & ~SDL_KMOD_GUI)) return cell(CellOp::kRunStay);
    if ((k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) || !(k.mod & SDL_KMOD_SHIFT)) return false;
    return run_cell();
}

// ---------------------------------------------------------------- the kernel

// Code cells of a notebook's script (by their places) to run, after those
// waiting: each said to be busy (In [*]), with its code as it is now.
void NotebookFeature::queue(Doc& d, const std::vector<size_t>& cells, bool debug) {
    if (!runs(d)) return;
    NotebookTab& nb = *d.nb;
    const std::vector<NotebookCell> now = notebook_cells(d.ed.buf.text(0, d.ed.buf.size()));
    std::vector<NotebookCell> model = aligned(now, *nb.cells);
    bool any = false;
    for (const size_t i : cells) {
        if (i >= now.size() || now[i].kind != "code" || now[i].source.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        NotebookCell& c = model[i];
        if (!c.key) c.key = ++nb.keys;
        c.busy = true;
        nb.waiting.push_back({c.key, now[i].source, static_cast<u32>(i), false, debug, now_ns()});
        any = true;
    }
    if (!any) return;
    nb.cells = std::make_shared<const std::vector<NotebookCell>>(std::move(model));
    nb.gen = ++models;
    status_.redraw();
    next(d);
}


// A notebook's kernel started: with the project's Python (its subproject's,
// if the notebook is in one), in the folder being worked in if the notebook
// is in it, else the notebook's own; working in the notebook's folder.
// False: it could not be (said).
namespace {

// blit's cache's record of the notebooks given a Jupyter kernel: by each
// one's path, {"jupyter": kernelspec or server URL, "kernel": the server's kernelspec}.
std::string jupyter_choices_path() { return cache_dir().empty() ? std::string() : cache_dir() + "/notebook-kernels.json"; }

}  // namespace

void NotebookFeature::jupyter_read(Doc& d) {
    NotebookTab& nb = *d.nb;
    if (nb.jupyter_read) return;
    nb.jupyter_read = true;
    std::string text;
    json::Doc doc;
    if (d.ed.path.empty() || !fs_read(jupyter_choices_path(), &text) || !doc.parse(text)) return;
    const json::Value v = doc.root()[full_path(d.ed.path)];
    nb.jupyter = std::string(v["jupyter"].str());
    nb.jupyter_kernel = std::string(v["kernel"].str());
}

void NotebookFeature::jupyter_keep(Doc& d) {
    NotebookTab& nb = *d.nb;
    const std::string path = jupyter_choices_path();
    if (path.empty() || d.ed.path.empty()) return;
    std::string text;
    json::Doc doc;
    std::map<std::string, std::pair<std::string, std::string>> all;
    if (fs_read(path, &text) && doc.parse(text))
        for (json::Value v : doc.root()) all[std::string(v.key())] = {std::string(v["jupyter"].str()), std::string(v["kernel"].str())};
    if (nb.jupyter.empty()) all.erase(full_path(d.ed.path));
    else all[full_path(d.ed.path)] = {nb.jupyter, nb.jupyter_kernel};
    json::Writer w;
    w.begin_object();
    for (const auto& [k, v] : all) w.key(k).begin_object().key("jupyter").value(v.first).key("kernel").value(v.second).end_object();
    w.end_object();
    std::string err;
    (void)fs_mkdirs(cache_dir(), &err);  // (what is made in it says if this failed)
    (void)fs_write(path, w.out + "\n", &err);  // (remembered for the next time only)
}

// "Choose the notebook's kernel…": blit's own (the project's Python), a
// Jupyter kernelspec of the project's Python's (jupyter_client's list), or
// a Jupyter server (its URL and token, then the kernelspec there). The
// kernel running ends; the next cell starts the one chosen.
void NotebookFeature::choose_kernel() {
    Doc* d = notebooks_.nb_of(*docs_.front_doc());
    if (!d || d->nb->lang == "matlab") return status_.notify("Not a Python or Jupyter notebook", 1);
    const std::string folder = nb_folder(*d, workspace_.default_workdir());
    const std::optional<PyFound> py = python_.python_known(folder);
    const std::string python = py ? py->command : std::string("python3");
    status_.notify("Looking for the Jupyter kernels\xE2\x80\xA6");
    const u64 id = d->id;
    tasks_.job([this, python, folder, id](std::stop_token) -> std::function<void()> {
        std::string out;
        fs_run(folder, python + " -c " + sh_word("import json\ntry:\n    from jupyter_client.kernelspec import KernelSpecManager\n    s = KernelSpecManager().get_all_specs()\nexcept Exception:\n    s = {}\nprint(json.dumps({k: [v['spec'].get('display_name', k), v['spec'].get('language', '')] for k, v in s.items()}))") + " 2>/dev/null", &out, 30000);
        return [this, out, id] {
            status_.unnotify("Looking for the Jupyter kernels\xE2\x80\xA6");
            Doc* nd = docs_.find_doc(id);
            if (!nd || !nd->nb) return;
            std::vector<std::string> items = {"blit's kernel \xC2\xB7 the project's Python"}, names = {""};
            json::Doc doc;
            if (doc.parse(out))
                for (json::Value v : doc.root()) {
                    items.push_back(std::string(v.key()) + " \xC2\xB7 " + std::string(v.at(0).str()) + (v.at(1).str().empty() ? "" : " (" + std::string(v.at(1).str()) + ")"));
                    names.emplace_back(v.key());
                }
            items.emplace_back("A Jupyter server\xE2\x80\xA6");
            status_.choose("Kernel for " + nd->title, std::move(items), [this, id, names](int i) {
                Doc* x = docs_.find_doc(id);
                if (!x || !x->nb || i < 0) return;
                if (static_cast<size_t>(i) < names.size()) return use_kernel(*x, names[static_cast<size_t>(i)], {});
                status_.ask("Jupyter server (its URL with its token: http://host:8888/?token=\xE2\x80\xA6)", x->nb->jupyter.starts_with("http") ? x->nb->jupyter : std::string(),
                          [this, id](const std::string& url) {
                              if (url.empty()) return;
                              status_.ask("Its kernel (a kernelspec's name there; empty: the server's default)", {}, [this, id, url](const std::string& kernel) {
                                  if (Doc* y = docs_.find_doc(id); y && y->nb) use_kernel(*y, url, kernel);
                              });
                          }, AskKeep::kNever);
            });
        };
    });
}

void NotebookFeature::use_kernel(Doc& d, const std::string& jupyter, const std::string& kernel) {
    NotebookTab& nb = *d.nb;
    nb.jupyter_read = true;
    nb.jupyter = jupyter;
    nb.jupyter_kernel = kernel;
    jupyter_keep(d);
    end_kernel(nb);
    if (nb.running.key) put_running(d, false);
    nb.running = {};
    drop_waiting(d);
    nb.count = -1;
    status_.notify(jupyter.empty() ? std::string("The notebook runs in blit's kernel, with the project's Python")
           : jupyter.starts_with("http") ? "The notebook runs in a kernel on the Jupyter server" + (kernel.empty() ? std::string() : " (" + kernel + ")")
                                         : "The notebook runs in Jupyter's " + jupyter + " kernel");
    status_.redraw();
}

bool NotebookFeature::start(Doc& d) {
    NotebookTab& nb = *d.nb;
    const std::string folder = nb_folder(d, workspace_.default_workdir());
    const std::string* root = workspace_.open_folder();
    const std::string dir = root && folder.starts_with(*root + "/") ? *root : folder;
    const std::optional<PyFound> py = python_.python_known(folder);
    auto k = std::make_unique<Kernel>();
    std::string err;
    jupyter_read(d);
    k->belongs(kernel_owner(d, nb.script ? "script" : "notebook", "python", nb.jupyter));
    std::string exports = project_env_exports(project_env(folder, 0).vars) + "export BLIT_DATA_ID=" + Kernel::new_data() + "; ";
    if (!nb.jupyter.empty())  // (a Jupyter kernel's: the helper a bridge to it; to which is told it, not put in the command line, as a server's URL holds its token)
        exports += "export BLIT_JUPYTER=-; " + (nb.jupyter_kernel.empty() ? std::string() : "export BLIT_JUPYTER_KERNEL=" + sh_word(nb.jupyter_kernel) + "; ");
    if (!k->start(py ? py->command : std::string("python3"), dir, folder, kernel_wake, &err, exports, workspace_.config().python_kernel_wrap)) {
        status_.notify("The kernel could not start: " + err, 2);
        return false;
    }
    if (!nb.jupyter.empty()) k->jupyter(nb.jupyter);
    nb.kernel = std::move(k);
    nb.lost.clear();
    nb.past = false;  // (one joined again and still catching up has gone)
    nb.ipython = false;
    nb.version.clear();
    nb.python.clear();
    return true;
}

// ---------------------------------------------------------------- kernels that outlive blit

// Whose a kernel is, as its keeper knows it: the file's, by its path on its
// machine; and whether it goes on once blit has gone.
Kernel::Owner NotebookFeature::kernel_owner(const Doc& d, const std::string& kind, const std::string& lang, const std::string& jupyter) const {
    Kernel::Owner o;
    std::string host;
    std::string path = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    if (std::string there; split_remote(path, &host, &there)) path = there;
    o.labels = {{"path", path}, {"kind", kind}, {"lang", lang}, {"jupyter", jupyter.starts_with("http") ? "server" : jupyter}};
    const Config& c = workspace_.config();
    o.keep = keeping.on && c.notebook_keep_kernels && !path.empty();
    o.idle_s = c.notebook_keep_idle > 0 ? std::max<u64>(static_cast<u64>(c.notebook_keep_idle * 3600), 1) : 0;
    o.measure = !jupyter.starts_with("http");  // (a bridge to a server: the kernel is not here)
    return o;
}

// The kernel this file had, still running without a blit, joined again.
void NotebookFeature::rejoin(Doc& d, const KernelKept& k) {
    if (!d.nb) script_tab(d), d.nb->view_due = true;
    NotebookTab& nb = *d.nb;
    if (nb.kernel) return;
    jupyter_read(d);
    nb.kernel = std::make_unique<Kernel>();
    nb.kernel->belongs(kernel_owner(d, nb.script ? "script" : "notebook", "python", nb.jupyter));
    nb.kernel->rejoin(k, nb_folder(d, workspace_.default_workdir()), kernel_wake);
    nb.lost.clear();
    nb.past = true;
    nb.past_cells.clear();
}

// It is known whether there was one: the cells asked to run meanwhile are.
void NotebookFeature::looked_for(Doc& d) {
    if (d.nb) next(d);
}

// Blit quits: a kernel to be kept is let go of as it is.
void NotebookFeature::leave(const Doc& d) {
    if (!d.nb || !d.nb->kernel) return;
    d.nb->kernel->leave();
    d.nb->kernel.reset();
}

// A cell run before (or waiting to run then), as its kernel says: the one
// with that code now, the nearest to where it was; else the one that is
// there. Its key ("" cells: a key no cell has).
u64 NotebookFeature::cell_before(Doc& d, const std::string& code, size_t at, bool busy) {
    NotebookTab& nb = *d.nb;
    const std::vector<NotebookCell> now = notebook_cells(d.ed.buf.text(0, d.ed.buf.size()));
    const size_t i = nearest_cell(now.size(), at, [&](size_t k) { return now[k].kind == "code" && now[k].source == code; }, [&](size_t k) { return now[k].kind == "code"; });
    if (i >= now.size()) return ++nb.keys;
    std::vector<NotebookCell> model = aligned(now, *nb.cells);
    NotebookCell& c = model[i];
    if (!c.key) c.key = ++nb.keys;
    const u64 key = c.key;
    if (busy) c.busy = true;
    nb.cells = std::make_shared<const std::vector<NotebookCell>>(std::move(model));
    nb.gen = ++models;
    return key;
}

// A cell of SQL, as the kernel is asked to run it.
static KernelSql sql_of(const std::string& code) {
    KernelSql q;
    (void)kernel_sql_read(code, &q, &q.why);
    return q;
}

// What the kernel's keeper is to know, as it is now: whose it is, the cells
// that are to run next (it runs them should blit go), and that the file has
// all the outputs so far (a notebook's: saved, and not without them).
void NotebookFeature::keep_up(Doc& d) {
    NotebookTab& nb = *d.nb;
    if (nb.view_due && docs_.front_doc() == &d) {
        nb.view_due = false;
        pages_.md_view_beside(false);
    }
    if (!nb.kernel || nb.past) return;
    nb.kernel->belongs(kernel_owner(d, nb.script ? "script" : "notebook", "python", nb.jupyter));
    std::vector<Kernel::Waiting> next_ones;
    for (const NotebookTab::Run& r : nb.waiting) {
        if (nb.running.database || on_database(r.code)) break;  // (those after one on a database wait for it, which takes a blit)
        next_ones.push_back({r.key, r.code, r.at});
        if (is_sql_magic(r.code)) next_ones.back().sql = std::make_shared<const KernelSql>(sql_of(r.code));
    }
    nb.kernel->waiting(next_ones, next_ones.empty() ? 0 : notebooks_.nb_view_room(d));
    if (!nb.script && !d.ed.modified() && !workspace_.config().python_strip_outputs) nb.kernel->saved();
}

// The next cell waiting sent to the kernel, if none is running (the kernel
// started, if it has not been).
void NotebookFeature::next(Doc& d) {
    NotebookTab& nb = *d.nb;
    if (nb.running.key || nb.waiting.empty() || nb.past || keeping.looking.contains(d.id)) return;
    if (nb.lang == "matlab") {  // (a MATLAB script's section: in the MATLAB blit keeps running)
        nb.running = std::move(nb.waiting.front());
        nb.waiting.pop_front();
        nb.started = false;
        nb.outs.clear();
        nb.clear_next = false;
        nb.began_ns = now_ns();
        matlab_.matlab_eval(matlab_section(nb.running.code, d.ed.buf.text(0, d.ed.buf.size())), [this, doc = d.id, key = nb.running.key](const MatlabSaid& e) { matlab_said(doc, key, e); });
        return;
    }
    if (on_database(nb.waiting.front().code)) return database_begin(d);
    if (!nb.kernel) {
        // (The project's Python first: the cells wait, said to be busy, until it is known.)
        if (const std::string folder = nb_folder(d, workspace_.default_workdir()); !python_.python_known(folder)) {
            python_.python_when(folder, [this, id = d.id] {
                if (Doc* x = docs_.find_doc(id); x && x->nb) next(*x);
            });
            return;
        }
        if (!start(d)) return drop_waiting(d);
    }
    nb.running = std::move(nb.waiting.front());
    nb.waiting.pop_front();
    nb.started = false;
    nb.outs.clear();
    nb.clear_next = false;
    nb.asked_ns = std::max(nb.asked_ns, nb.running.asked);  // (not now: its Python may have been looked for, or another cell run, while the user went on typing)
    if (is_sql_magic(nb.running.code)) return nb.kernel->run_sql(nb.running.key, sql_of(nb.running.code), nb.running.at);  // (over the frames of the notebook's own kernel, by DuckDB in it)
    if (nb.running.debug) return debug_begin(d);
    nb.kernel->run(nb.running.key, nb.running.code, notebooks_.nb_view_room(d), workspace_.config().python_autoreload, nb.running.at);
}

void NotebookFeature::database_run(DatabaseAsk ask) { notebooks_.sql_cell_run(std::move(ask)); }
u64 NotebookFeature::database_rows(u64 tab, const std::string& title, std::shared_ptr<TableSource> rows) { return notebooks_.sql_cell_rows(tab, title, std::move(rows)); }

// The next cell waiting, which names a database, sent there; what it gave
// put in the notebook, and the next sent.
void NotebookFeature::database_begin(Doc& d) {
    NotebookTab& nb = *d.nb;
    nb.running = std::move(nb.waiting.front());
    nb.waiting.pop_front();
    nb.started = false;
    nb.outs.clear();
    nb.clear_next = false;
    DatabaseAsk ask;
    nb.running.database = ask.stop;
    ask.code = nb.running.code, ask.path = d.ed.path;
    ask.began = [this, doc = d.id, run = ask.stop](const std::string&) {
        Doc* const x = docs_.find_doc(doc);
        if (x && x->nb && x->nb->running.database == run) x->nb->started = true;
    };
    ask.done = [this, doc = d.id, run = ask.stop](const DatabaseSaid& said) { database_said(doc, run, said); };
    database_run(std::move(ask));
}

void NotebookFeature::database_said(u64 doc, const std::stop_source& run, const DatabaseSaid& said) {
    Doc* const d = docs_.find_doc(doc);
    if (!d || !d->nb || d->nb->running.database != run) return;  // (let go of meanwhile)
    NotebookTab& nb = *d->nb;
    const u64 key = nb.running.key;
    status_.redraw();
    if (!said.why.empty()) {  // (not run: what it gave before stays)
        status_.notify("Not run: " + said.why, 1);
        nb.running = {};
        remodel(*d, [&](NotebookCell& c) {
            if (c.key == key) c.busy = false;
        });
        drop_waiting(*d);
        return;
    }
    for (const std::string& o : said.outputs) nb.outs.add(o);
    nb.count = -1;  // (no kernel counts it)
    nb.rows.erase(key), nb.database_rows.erase(key);
    if (said.rows) nb.database_rows[key] = {said.rows, said.title};
    nb.costs[key].ran({said.ms});  // (its time: the database's memory is not known)
    put_running(*d, false);
    nb.running = {};
    if (nb.costs_doc) costs_shown(*d, false);
    if (!said.ok) drop_waiting(*d);  // (as Jupyter: after an error, nothing more)
    if (nb.waiting.empty()) nb.reacting = false;
    next(*d);
}

// What the kernels have said, put in their notebooks: a cell started (its
// outputs gone), its outputs as they come, and its end (and the next sent);
// a kernel that ended without being asked to, said.
void NotebookFeature::sync() {
    const u64 began = now_ns();
    struct Spent {
        u64& into;
        u64 began;
        ~Spent() { into += now_ns() - began; }
    } spent{spent_ns, began};
    for (Doc* dp : docs_.open_docs()) {
        if (!dp->nb || !dp->nb->kernel) continue;
        Doc& d = *dp;
        NotebookTab& nb = *d.nb;
        const std::vector<Kernel::Event> events = nb.kernel->poll();
        if (events.empty()) continue;
        bool gone = false;     // (it has ended, and that is among these)
        bool touched = false;  // (the running cell's outputs, to put in the model)
        size_t before = 0;     // (how many cells it ran that the file has nothing of)
        std::vector<NotebookTab::Run> older;  // (those that waited there)
        for (Kernel::Event e : events) {
            if (const auto it = nb.past_cells.find(e.cell); it != nb.past_cells.end() && e.kind != Kernel::Event::kValue) e.cell = it->second;
            const bool its = nb.running.key && e.cell == nb.running.key;
            switch (e.kind) {
                case Kernel::Event::kDap: break;  // (its listener's)
                case Kernel::Event::kReady: {
                    nb.ipython = e.flag;
                    const size_t nl = e.text.find('\n');
                    nb.version = e.text.substr(0, nl);
                    nb.python = nl == std::string::npos ? std::string() : e.text.substr(nl + 1);
                    break;
                }
                case Kernel::Event::kStart:
                    if (!its) break;
                    nb.started = true;
                    nb.count = e.count;
                    nb.outs.clear();
                    touched = true;
                    break;
                case Kernel::Event::kOutput:
                    if (!its) break;
                    if (nb.clear_next) nb.outs.clear(), nb.clear_next = false;
                    touched |= nb.outs.add(e.text);
                    break;
                case Kernel::Event::kClear:
                    if (!its) break;
                    if (e.flag) nb.clear_next = true;
                    else nb.outs.clear(), touched = true;
                    break;
                case Kernel::Event::kAsks:
                    if (its) nb.asks = KernelAsk{nb.running.key, e.count, e.text, e.flag, nb.past ? 0 : nb.asked_ns};
                    break;
                case Kernel::Event::kAsksNoMore:
                    if (nb.asks && nb.asks->number == e.count) nb.asks.reset();
                    break;
                case Kernel::Event::kValue:  // ("Show the value at the cursor": its table, in a tab)
                    if (e.text.find("\"vars\": true") != std::string::npos) {  // (its variables)
                        if (nb.values_due) --nb.values_due;
                        variables_shown(d, e.text);
                        break;
                    }
                    if (e.text.find("\"complete\": true") != std::string::npos) {  // (completion, asked as one typed)
                        if (nb.values_due) --nb.values_due;
                        complete_answer(d, e.text);
                        break;
                    }
                    if (nb.values_due) --nb.values_due;
                    value_shown(d, e.text);
                    break;
                case Kernel::Event::kAsked: {  // (a cell it ran without this blit: running, till its end comes)
                    const bool own = std::ranges::any_of(nb.waiting, [&](const NotebookTab::Run& w) { return w.key == e.cell; });  // (this blit's, that waited while the connection was down)
                    if (own) std::erase_if(nb.waiting, [&](const NotebookTab::Run& w) { return w.key == e.cell; });
                    const u64 key = own ? e.cell : cell_before(d, e.text, static_cast<size_t>(std::max<i64>(e.count, 0)), !e.saved);
                    if (!own) nb.past_cells[e.cell] = key;
                    nb.running = {key, e.text, static_cast<u32>(std::max<i64>(e.count, 0)), e.saved};
                    nb.started = false;
                    nb.outs.clear();
                    nb.clear_next = false;
                    before += !own && !e.saved;
                    break;
                }
                case Kernel::Event::kWaits: {
                    const u32 at = static_cast<u32>(std::max<i64>(e.count, 0));
                    const u64 key = cell_before(d, e.text, at, true);
                    if (std::ranges::none_of(nb.waiting, [&](const NotebookTab::Run& w) { return w.key == key; })) older.push_back({key, e.text, at});
                    break;
                }
                case Kernel::Event::kLive:
                    nb.past = false;
                    nb.waiting.insert(nb.waiting.begin(), older.begin(), older.end());  // (before any asked for since)
                    older.clear();
                    status_.notify("The kernel is as it was left" + std::string(nb.running.key ? ", still running a cell" : before ? ", with what its cells gave meanwhile" : ""));
                    break;
                case Kernel::Event::kCost: {
                    nb.costs[e.cell].ran({e.cost.ms, e.cost.before, e.cost.most, e.cost.after});
                    ++nb.gen;
                    if (nb.costs_doc && !nb.past) costs_shown(d, false);
                    break;
                }
                case Kernel::Event::kDone:
                    if (!its) break;
                    nb.asks.reset();
                    took_run(nb, nb.running.key, nb.running.code, e.text);
                    if (is_sql_magic(nb.running.code)) {
                        json::Doc said;
                        const json::Value r = said.parse(e.text) ? said.root()["result"] : json::Value();
                        nb.rows.erase(nb.running.key), nb.database_rows.erase(nb.running.key);
                        if (!r["path"].str().empty()) nb.rows[nb.running.key] = {std::string(r["path"].str()), sql_rows_title(r["name"].str(), nb.running.code)};
                    }
                    nb.count = e.count;
                    if (!nb.running.saved) put_running(d, false);
                    touched = false;
                    nb.running = {};
                    if (nb.past) break;
                    if (nb.kernel->remote()) build_.ran_there(d.ed.path);  // (what the cell wrote there, looked for)
                    if (!e.flag) drop_waiting(d);  // (as Jupyter: after an error, nothing more)
                    if (const u64 key = std::exchange(nb.debug_again, 0)) debug_again(d.id, key);
                    if (nb.vars_doc && panels_.tab_open(nb.vars_doc)) nb.kernel->variables(++nb.values), ++nb.values_due;  // (its variables' tab, as they are now)
                    else nb.vars_doc = 0;
                    // (notebook.reactive: the cells below it that are stale now, run; not again for those.)
                    if (nb.waiting.empty() && nb.reacting) nb.reacting = false;
                    else if (nb.waiting.empty() && e.flag && workspace_.config().notebook_reactive && !nb.history.empty()) {
                        const std::vector<NotebookCell> cells_now = notebook_cells(d.ed.buf.text(0, d.ed.buf.size()));
                        const std::vector<CellMatch> m = notebook_match(cells_now, *nb.cells);
                        size_t ran = ~size_t{0};
                        for (size_t i = 0; i < cells_now.size(); ++i)
                            if (m[i].at >= 0 && (*nb.cells)[static_cast<size_t>(m[i].at)].key == nb.history.back().key) ran = i;
                        if (ran != ~size_t{0})
                            if (const std::vector<size_t> below = stale_cells(d, ran); !below.empty()) nb.reacting = true, queue(d, below);
                    }
                    break;
                case Kernel::Event::kEnded: {
                    gone = true;
                    const bool went = !nb.running.database;  // (the cell running: one on a database goes on)
                    nb.asks.reset();
                    nb.values_due = 0;  // (what was asked of it will not come)
                    nb.past = false;
                    for (auto& [id, done] : std::exchange(nb.parts, {})) done({}, "the kernel has stopped");
                    if (nb.lost.empty()) nb.lost = host_down(d);
                    if (std::string host, there; nb.lost.empty() && e.flag && split_remote(d.ed.path, &host, &there)) nb.lost = host;  // (the machine lost it: connected again already)
                    if (!nb.lost.empty()) {  // (its connection went: that is why)
                        status_.notify("The kernel has stopped: the connection to " + nb.lost + " was lost", 2);
                        if (nb.running.key && went) put_running(d, false), touched = false;
                        if (went) nb.running = {};
                        drop_waiting(d);
                        break;
                    }
                    // (Said with the last line of what it wrote as errors; all of it in the messages.)
                    std::string why = e.text;
                    while (!why.empty() && (why.back() == '\n' || why.back() == ' ')) why.pop_back();
                    const size_t nl = why.rfind('\n');
                    std::string last = why.substr(nl == std::string::npos ? 0 : nl + 1);
                    if (const std::string program = shell_not_found(why); !program.empty()) {  // (its Python, or uv, not there: which, and where)
                        std::string host, there;
                        split_remote(d.ed.path, &host, &there);
                        last = not_installed(program, host);
                    }
                    const std::string said = "The kernel has stopped" + (why.empty() ? std::string() : ": " + last);
                    status_.notify(said, 2, nl == std::string::npos ? std::string() : said + "\n" + why);
                    if (nb.running.key && nb.kernel->remote()) build_.ran_there(d.ed.path);
                    if (nb.running.key && went) put_running(d, false), touched = false;
                    if (went) nb.running = {};
                    drop_waiting(d);
                    break;
                }
            }
        }
        if (touched) nb.put_due = true;
        if (nb.put_due && now_ns() >= nb.put_ns + kPutNs) put_running(d, true, true);
        if (gone) nb.kernel.reset();  // (started again when a cell next runs; one that ends just now is heard of next time)
        status_.redraw();
        next(d);
    }
}

// A running cell's outputs not yet in the model: how long until they are
// put there (-1: none are waiting).
int NotebookFeature::wait_ms() const {
    int wait = -1;
    const u64 now = now_ns();
    for (const Doc* d : docs_.open_docs()) {
        if (!d->nb || !d->nb->put_due || !d->nb->running.key) continue;
        const u64 at = d->nb->put_ns + kPutNs;
        const int ms = at > now ? static_cast<int>((at - now + 999'999) / 1'000'000) : 0;
        if (wait < 0 || ms < wait) wait = ms;
    }
    return wait;
}

void NotebookFeature::tick() {
    for (Doc* d : docs_.open_docs())
        if (d->nb) keep_up(*d);
    if (wait_ms() != 0) return;
    const u64 now = now_ns();
    struct Spent {
        u64& into;
        u64 began;
        ~Spent() { into += now_ns() - began; }
    } spent{spent_ns, now};
    for (Doc* d : docs_.open_docs())
        if (d->nb && d->nb->put_due && d->nb->running.key && now >= d->nb->put_ns + kPutNs) {
            put_running(*d, true, true);
            status_.redraw();
        }
}

// "Run all the cells": each code cell of the notebook in turn.
void NotebookFeature::run_all() {
    // (A MATLAB script's sections, %% or none: run in MATLAB as a
    // notebook's cells are. "Run all the MATLAB sections" said "Not a
    // notebook" of every plain .m.)
    if (Doc& front = *docs_.front_doc(); !front.nb && !front.term && !front.read_only && docs_.doc_language(front) == "matlab") {
        if (!matlab_here(front)) {  // (no %% sections: the whole script, as MATLAB's Run does)
            if (!build_.build_run_named("Run the file")) status_.notify("The script has no %% sections, and the Build tab has no MATLAB \"Run the file\"", 1);
            return;
        }
        matlab_begin(front);
    }
    Doc* d = notebooks_.nb_of(*docs_.front_doc());
    if (!d) return status_.notify(docs_.doc_language(*docs_.front_doc()) == "matlab" ? "MATLAB could not take the file's sections (is MATLAB installed? File > Install a missing program\xE2\x80\xA6)" : "Not a notebook", 1);
    std::vector<size_t> all;
    const std::vector<NotebookCell> now = notebook_cells(d->ed.buf.text(0, d->ed.buf.size()));
    for (size_t i = 0; i < now.size(); ++i) all.push_back(i);
    queue(*d, all);
}

// "Interrupt the kernel": Ctrl+C in the cell running (the cells waiting do
// not run: it ends in an error).
void NotebookFeature::interrupt() {
    Doc* d = notebooks_.nb_of(*docs_.front_doc());
    if (!d) return status_.notify("Not a notebook");
    if (d->nb->lang == "matlab") return matlab_.matlab_interrupt();
    if (d->nb->running.database) return static_cast<void>(d->nb->running.database->request_stop());
    if (d->nb->kernel && d->nb->running.key) d->nb->kernel->interrupt();
}

// "Restart the kernel": it ends (what it was running and what was waiting
// with it; their outputs so far stay) and starts again, its counts from 1.
void NotebookFeature::restart() {
    Doc* d = notebooks_.nb_of(*docs_.front_doc());
    if (!d) return status_.notify("Not a notebook");
    NotebookTab& nb = *d->nb;
    if (nb.lang == "matlab") {  // (MATLAB's: started again; what it was running ends with it)
        drop_waiting(*d);
        matlab_.matlab_restart();
        nb.count = -1;
        return;
    }
    end_kernel(nb);
    if (nb.running.key) put_running(*d, false);
    nb.running = {};
    drop_waiting(*d);
    nb.history.clear();  // (what the cells read and wrote: of the kernel that has gone)
    nb.wrote.clear();
    ++nb.gen;
    start(*d);
    status_.redraw();
}

// A notebook's tab closed: its kernel ends.
void NotebookFeature::forget(const Doc& d) {
    if (!d.nb || (!d.nb->kernel && !d.nb->running.database)) return;
    end_kernel(*d.nb);  // (kept or not: it goes with its tab)
    d.nb->running = {};
    d.nb->waiting.clear();
}

// For the tests: until no notebook has a kernel, each that ended (its
// machine lost it, say) heard of and said; 30 s at most.
bool NotebookFeature::kernel_end_wait() {
    return tasks_.settle_until(
        [&] {
            for (Doc* d : docs_.open_docs())
                if (d->nb && d->nb->kernel) return false;
            return true;
        },
        30'000);
}

// For the tests: until no notebook's kernel is running a cell or has one
// waiting, and each has said it is ready (or, `started`, until a cell is
// running and has given an output); 30 s at most. False: it did not come to that.
bool NotebookFeature::kernel_wait(bool started) {
    auto done = [&] {
        bool ok = !started;
        for (Doc* d : docs_.open_docs()) {
            if (!started && keeping.looking.contains(d->id)) ok = false;
            if (!d->nb) continue;
            const NotebookTab& nb = *d->nb;
            if (started && nb.running.key && nb.started && !nb.outs.empty()) ok = true;
            if (!started && (nb.running.key || !nb.waiting.empty() || nb.values_due || nb.past || (nb.kernel && (nb.kernel->pid() < 0 || nb.kernel->asking())))) ok = false;
        }
        return ok;
    };
    if (!tasks_.settle_until(done, 30'000)) return false;
    for (Doc* d : docs_.open_docs())  // (what has come so far, in the model now, not in a moment)
        if (d->nb && d->nb->put_due && d->nb->running.key) put_running(*d, true, true);
    frame_.frame_now();
    return true;
}

// The kernel of a notebook (or of the one a view shows), for the status
// bar: what it is (IPython or Python, its version, and the virtual
// environment, or the program, it runs in) and whether it is running a
// cell; "" when the tab is neither.
std::string NotebookFeature::kernel_status(Doc& d, bool* lost) {
    Doc* src = notebooks_.nb_of(d);
    if (!src) return {};
    const NotebookTab& nb = *src->nb;
    if (nb.lang == "matlab") {
        const std::string m = matlab_.matlab_dump();
        const bool busy = nb.running.key || !nb.waiting.empty();
        if (m.starts_with("octave: ")) return "Octave" + (m == "octave: ready" ? std::string(busy ? " \xC2\xB7 busy" : " \xC2\xB7 idle") : m == "octave: starting" ? " starting\xE2\x80\xA6" : " \xC2\xB7 stopped at debug>");
        if (m.starts_with("matlab: none")) return busy ? "MATLAB starting\xE2\x80\xA6" : "MATLAB not running";
        if (m.starts_with("matlab: starting")) return "MATLAB starting\xE2\x80\xA6";
        if (m.find(" K>>") != std::string::npos) return "MATLAB \xC2\xB7 stopped at K>>";
        return std::string("MATLAB") + (busy ? " \xC2\xB7 busy" : " \xC2\xB7 idle");
    }
    if (!nb.lost.empty()) {  // (gone with its connection: red, until a kernel starts again)
        *lost = true;
        return "kernel lost with " + nb.lost;
    }
    if (!nb.kernel) return "no kernel";
    if (nb.kernel->pid() < 0) return "kernel starting\xE2\x80\xA6";
    if (const std::string down = host_down(*src); !down.empty()) return "kernel waiting for " + down;  // (kept running there meanwhile)
    if (nb.asks) return "kernel waits for input";
    if (!nb.jupyter.empty())  // (Jupyter's: its kernelspec and language, on the server, if one)
        return "Jupyter " + nb.version + (nb.jupyter.starts_with("http") ? " on the server" : "") + (nb.running.key || !nb.waiting.empty() ? " \xC2\xB7 busy" : " \xC2\xB7 idle");
    std::string where = nb.python;
    if (const size_t venv = where.find("/.venv/"); venv != std::string::npos) where = ".venv";
    else where = where.substr(where.find_last_of('/') + 1);
    const bool busy = nb.running.key || !nb.waiting.empty();
    return std::string(nb.ipython ? "IPython, Python " : "Python ") + nb.version + (where.empty() ? "" : " (" + where + ")") + (busy ? " \xC2\xB7 busy" : " \xC2\xB7 idle");
}

// The machine a notebook's kernel runs on, when its connection there is
// down ("" if it is up, or the kernel is here).
std::string NotebookFeature::host_down(const Doc& d) {
    std::string host, there;
    if (!d.nb || !d.nb->kernel || !d.nb->kernel->remote() || !split_remote(d.ed.path, &host, &there)) return {};
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->host() == host) return r->state() == Remote::kReady ? std::string() : host;
    return {};
}

// A connection has come up or gone down: a kernel there that went with it
// says so (in red, in the status bar). (One the agent there keeps running
// has not gone: it waits for the connection to come back, and its end, if
// it does end, says so as any kernel's.)
void NotebookFeature::connections() {
    for (Doc* d : docs_.open_docs())
        if (d->nb && d->nb->lost.empty() && d->nb->kernel && d->nb->kernel->ended()) d->nb->lost = host_down(*d);
}

// For the tests: the kernel of the notebook in front: what it is, its
// process, whether a cell is running, and how many wait.
std::string NotebookFeature::kernel_dump() {
    Doc* d = notebooks_.nb_of(*docs_.front_doc());
    if (!d) return "not a notebook";
    const NotebookTab& nb = *d->nb;
    if (!nb.lost.empty()) return "lost with " + nb.lost;
    if (!nb.kernel) return "no kernel";
    std::string out = std::string(nb.ipython ? "ipython" : "python") + " pid " + std::to_string(nb.kernel->pid());
    out += nb.running.key ? std::string(nb.started ? " running" : " sent") : std::string(" idle");
    if (!nb.waiting.empty()) out += " " + std::to_string(nb.waiting.size()) + " waiting";
    return out;
}

// The saved outputs of the cells on show (those whose text is as it was
// saved), each after its cell's last line.
void NotebookFeature::marks(FrameDesc& fd, Font& font) {
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || !d->nb) continue;
        NotebookTab& nb = *d->nb;
        if (nb.noted_rev != d->ed.revision() || nb.noted_gen != nb.gen || nb.noted_font != font.generation() || nb.noted_costs != workspace_.config().notebook_show_costs) {
            nb.noted_rev = d->ed.revision();
            nb.noted_gen = nb.gen;
            nb.noted_font = font.generation();
            nb.noted_costs = workspace_.config().notebook_show_costs;
            nb.notes.clear();
            nb.cells_of_notes.clear();
            nb.texts.clear();
            const std::string text = d->ed.buf.text(0, d->ed.buf.size());
            const std::vector<CellLines> lines = notebook_cell_lines(text);
            const std::vector<NotebookCell> now = notebook_cells(text);
            const std::vector<CellMatch> match = notebook_match(now, *nb.cells);
            for (size_t i = 0; i < now.size() && i < lines.size(); ++i) {
                if (now[i].kind != "code" || match[i].at < 0) continue;
                // (Stale: a name it read written by another cell since it ran, said on its first line.)
                std::string stale;
                for (const std::string& n : stale_names(nb, (*nb.cells)[static_cast<size_t>(match[i].at)].key)) stale += (stale.empty() ? "" : ", ") + n;
                if (!stale.empty()) {
                    const u64 at = lines[i].head;
                    const std::string said = "\xE2\x9F\xB3 stale: " + stale + " changed since it ran";  // ⟳
                    TextBox box;
                    box.resize(std::min<u32>(width_of(said), 120), 1);
                    put(box, font, 0, 0, said, ink::kWarning);
                    nb.cells_of_notes.push_back(std::move(box.cells));
                    nb.texts.push_back(std::to_string(at + 1) + ": " + said.substr(4));
                    const u64 start = d->ed.buf.line_start(at);
                    nb.notes.push_back({at, d->ed.col_between(start, d->ed.line_end(at)) + 3, nullptr, static_cast<u32>(nb.cells_of_notes.back().size())});
                }
                // (What it took when it last ran, on its "# %%" line.)
                const auto cost = workspace_.config().notebook_show_costs && match[i].same ? nb.costs.find((*nb.cells)[static_cast<size_t>(match[i].at)].key) : nb.costs.end();
                if (const std::string took = cost == nb.costs.end() ? std::string() : cell_cost_text(cost->second); !took.empty() && stale.empty() && lines[i].head != lines[i].first) {
                    const u64 at = lines[i].head;
                    TextBox box;
                    box.resize(std::min<u32>(width_of(took), 120), 1);
                    put(box, font, 0, 0, took, ink::kMuted);
                    nb.cells_of_notes.push_back(std::move(box.cells));
                    nb.texts.push_back(std::to_string(at + 1) + ": " + took);
                    const u64 start = d->ed.buf.line_start(at);
                    nb.notes.push_back({at, d->ed.col_between(start, d->ed.line_end(at)) + 3, nullptr, static_cast<u32>(nb.cells_of_notes.back().size())});
                }
                if (!match[i].same) continue;
                std::string said = (*nb.cells)[static_cast<size_t>(match[i].at)].output;
                if (said.empty()) continue;
                const u64 at = lines[i].end > lines[i].first ? lines[i].end - 1 : lines[i].head;
                if (!stale.empty() && at == lines[i].head) continue;  // (its one line has the stale note)
                said = "\xE2\x86\x92 " + said;  // →
                if (const std::vector<std::string> v = active_variants((*nb.cells)[static_cast<size_t>(match[i].at)].source, nb.lang == "matlab" ? "%" : "#"); !v.empty()) {
                    said += " \xC2\xB7 variant";  // (the variants it ran with)
                    for (size_t k = 0; k < v.size(); ++k) said += (k ? ", " : " ") + v[k];
                }
                TextBox box;
                box.resize(std::min<u32>(width_of(said), 120), 1);
                put(box, font, 0, 0, said, ink::kMuted);
                nb.cells_of_notes.push_back(std::move(box.cells));
                nb.texts.push_back(std::to_string(at + 1) + ": " + said.substr(4));
                const u64 start = d->ed.buf.line_start(at);
                nb.notes.push_back({at, d->ed.col_between(start, d->ed.line_end(at)) + 3, nullptr, static_cast<u32>(nb.cells_of_notes.back().size())});
            }
            for (size_t k = 0; k < nb.notes.size(); ++k) nb.notes[k].cells = nb.cells_of_notes[k].data();
        }
        if (nb.notes.empty()) continue;
        std::vector<GridNote>& notes = notes_[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        for (GridNote n : nb.notes) {
            for (const GridNote& o : g.notes)  // (after what is there: a slider)
                if (o.line == n.line && o.row < 0) n.col = std::max(n.col, o.col + o.count + 2);
            notes.push_back(n);
        }
        g.notes = notes;
    }
}

// For the tests: the notebook in front's notes, or that it is not one.
std::string NotebookFeature::dump() {
    const Doc& d = *docs_.front_doc();
    if (!d.nb) return "not a notebook";
    std::string out;
    for (const std::string& t : d.nb->texts) out += (out.empty() ? "" : " | ") + t;
    return out.empty() ? "no outputs" : out;
}

// For the tests: the cells of the notebook in front, as its model has them,
// a line each: its kind, its count, whether its text is the one its outputs
// are of (same), was changed since (changed), or is new, and its outputs'
// kinds.
std::string NotebookFeature::cells_dump() {
    const Doc& d = *docs_.front_doc();
    if (!d.nb) return "not a notebook";
    const std::vector<NotebookCell> now = notebook_cells(d.ed.buf.text(0, d.ed.buf.size()));
    const std::vector<CellMatch> match = notebook_match(now, *d.nb->cells);
    std::string out;
    for (size_t i = 0; i < now.size(); ++i) {
        const NotebookCell* m = match[i].at >= 0 ? &(*d.nb->cells)[static_cast<size_t>(match[i].at)] : nullptr;
        out += std::to_string(i + 1) + " " + now[i].kind;
        if (now[i].kind == "code") out += " [" + (m && m->busy ? std::string("*") : m && m->count >= 0 ? std::to_string(m->count) : std::string(" ")) + "]";
        out += !m ? " new" : match[i].same ? " same" : " changed";
        if (m && m->outputs)
            for (size_t at = 0; (at = m->outputs->find("\"output_type\": \"", at)) != std::string::npos;) {
                at += 16;
                out += " " + m->outputs->substr(at, m->outputs->find('"', at) - at);
            }
        out += "\n";
    }
    return out;
}


// The cells (their places in the script, in order) to run so that none is
// stale: those that are, and after them those that read what they write.
// `after`: only those below that cell.
std::vector<size_t> NotebookFeature::stale_cells(Doc& d, size_t after) {
    NotebookTab& nb = *d.nb;
    const std::vector<NotebookCell> now = notebook_cells(d.ed.buf.text(0, d.ed.buf.size()));
    const std::vector<CellMatch> match = notebook_match(now, *nb.cells);
    std::vector<size_t> out;
    std::set<std::string> dirty;
    for (size_t i = after == ~size_t{0} ? 0 : after + 1; i < now.size(); ++i) {
        if (now[i].kind != "code" || match[i].at < 0) continue;
        const u64 key = (*nb.cells)[static_cast<size_t>(match[i].at)].key;
        const NotebookTab::Ran* r = last_run(nb, key);
        if (!r) continue;
        const std::set<std::string> reads = run_reads(*r);
        const bool stale = !stale_names(nb, key).empty() || std::ranges::any_of(reads, [&](const std::string& n) { return dirty.contains(n); });
        if (!stale) continue;
        out.push_back(i);
        for (const std::string& n : run_writes(*r)) dirty.insert(n);
    }
    return out;
}

// "Run the stale cells": those whose inputs another cell has changed since
// they ran, and those that read what they write, in order.
void NotebookFeature::run_stale() {
    Doc* d = notebooks_.nb_of(*docs_.front_doc());
    if (!d || d->nb->lang != "python") return status_.notify("Not a Python notebook");
    const std::vector<size_t> which = stale_cells(*d);
    if (which.empty()) return status_.notify("No cell is stale");
    queue(*d, which);
    std::string names;
    for (const size_t i : which) names += (names.empty() ? "" : ", ") + std::to_string(i + 1);
    status_.notify("Running the stale cells: " + names);
}

// "Gather the code for this output": from the cell at the cursor's last
// run back through the runs before it, the statements that bound or changed
// what it read (and what they read, and so on), in the order they ran, as a
// new script beside the notebook.
void NotebookFeature::gather() {
    Doc* d = notebooks_.nb_of(*docs_.front_doc());
    if (!d || d->nb->lang != "python") return status_.notify("Not a Python notebook");
    NotebookTab& nb = *d->nb;
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    const std::vector<CellLines> lines = notebook_cell_lines(text);
    const std::vector<NotebookCell> now = notebook_cells(text);
    const std::vector<CellMatch> match = notebook_match(now, *nb.cells);
    const u64 line = d == docs_.front_doc() ? d->ed.buf.line_of(d->ed.cursor()) : 0;
    size_t k = 0;
    while (k + 1 < lines.size() && lines[k + 1].head <= line) ++k;
    if (k >= now.size() || now[k].kind != "code" || match[k].at < 0) return status_.notify("Put the cursor in a code cell that has run");
    const NotebookTab::Ran* target = last_run(nb, (*nb.cells)[static_cast<size_t>(match[k].at)].key);
    if (!target) return status_.notify("That cell has not run in this kernel: run it first");
    const size_t ti = static_cast<size_t>(target - nb.history.data());
    std::map<size_t, std::set<size_t>> keep;  // (run: its statements kept)
    for (size_t s = 0; s < target->stmts.size(); ++s) keep[ti].insert(s);
    std::set<std::string> needed = run_reads(*target);
    for (size_t h = ti; h-- > 0 && !needed.empty();) {
        const NotebookTab::Ran& r = nb.history[h];
        std::set<std::string> said;  // (what its statements say they write: the rest it changed out of sight)
        for (const NotebookTab::Stmt& st : r.stmts) said.insert(st.defs.begin(), st.defs.end()), said.insert(st.mods.begin(), st.mods.end());
        if (std::ranges::any_of(r.changed, [&](const std::string& n) { return needed.contains(n) && !said.contains(n); })) {  // (all of it)
            for (size_t s = 0; s < r.stmts.size(); ++s) keep[h].insert(s);
            for (const std::string& n : run_reads(r)) needed.insert(n);
            continue;
        }
        for (size_t s = r.stmts.size(); s-- > 0;) {
            const NotebookTab::Stmt& st = r.stmts[s];
            const bool binds = std::ranges::any_of(st.defs, [&](const std::string& n) { return needed.contains(n); });
            const bool changes = std::ranges::any_of(st.mods, [&](const std::string& n) { return needed.contains(n); });
            if (!binds && !changes) continue;
            keep[h].insert(s);
            for (const std::string& n : st.defs)
                if (std::ranges::find(st.mods, n) == st.mods.end()) needed.erase(n);  // (bound here: nothing before it needed for it)
            for (const std::string& n : st.reads) needed.insert(n);
        }
    }
    std::string out = "# Gathered by blit from " + d->ed.path.substr(d->ed.path.rfind('/') + 1) + ": the code behind cell " + std::to_string(k + 1) +
                      ", in the order it ran.\n# (By the names each statement read and wrote: what a call changed out of sight is not seen.)\n";
    size_t statements = 0;
    for (const auto& [h, stmts] : keep) {
        const NotebookTab::Ran& r = nb.history[h];
        int cell = -1;  // (where that cell is now)
        for (size_t i = 0; i < now.size(); ++i)
            if (match[i].at >= 0 && (*nb.cells)[static_cast<size_t>(match[i].at)].key == r.key) cell = static_cast<int>(i);
        out += "\n# %%" + (cell >= 0 ? " cell " + std::to_string(cell + 1) : std::string(" a cell since deleted")) + "\n";
        std::vector<std::string> code_lines;
        for (size_t at = 0; at <= r.code.size();) {
            const size_t nl = std::min(r.code.find('\n', at), r.code.size());
            code_lines.push_back(r.code.substr(at, nl - at));
            at = nl + 1;
        }
        for (const size_t s : stmts) {
            for (u32 l = r.stmts[s].first; l <= r.stmts[s].last && l >= 1 && l <= code_lines.size(); ++l) out += code_lines[l - 1] + "\n";
            ++statements;
        }
    }
    if (is_remote(d->ed.path)) return status_.notify("Gathering works on a notebook on this machine");
    const std::string base = d->ed.path.substr(0, d->ed.path.rfind('.'));
    std::string path = base + "-gathered.py";
    for (int n = 2; fs_kind(path); ++n) path = base + "-gathered-" + std::to_string(n) + ".py";
    std::string err;
    if (!fs_write(path, out, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    if (!docs_.open_file(path.c_str())) return;
    status_.notify("Gathered " + std::to_string(statements) + (statements == 1 ? " statement" : " statements") + " from " + std::to_string(keep.size()) + (keep.size() == 1 ? " run" : " runs") + " into " +
           path.substr(path.rfind('/') + 1));
}

// ---------------------------------------------------------------- MATLAB's sections

// A MATLAB script with %% sections: Ctrl+Return and Shift+Return run them
// (in the MATLAB blit keeps running, appmatlab.cpp), as a notebook's cells.
bool NotebookFeature::matlab_here(const Doc& d) {
    if (d.nb || d.drawn_over() || d.read_only) return false;
    if (docs_.doc_language(d) != "matlab" && !d.ed.path.ends_with(".m")) return false;
    const std::vector<CellLines> lines = notebook_cell_lines(d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 8u << 20)));
    return !lines.empty() && !(lines.size() == 1 && lines[0].head == lines[0].first);
}

// Its sections made a notebook's cells, run in MATLAB, their outputs (what
// each printed, its figures as pictures, its error) in the notebook's view
// beside it and after each section, a line; the file saved as its text.
bool NotebookFeature::matlab_begin(Doc& d) {
    if (!matlab_here(d)) return false;
    auto nb = std::make_shared<NotebookTab>();
    nb->script = true;
    nb->lang = "matlab";
    nb->cells = std::make_shared<const std::vector<NotebookCell>>(notebook_cells(d.ed.buf.text(0, d.ed.buf.size())));
    d.nb = std::move(nb);
    pages_.md_view_beside(true);  // (its view beside it, the keyboard staying here)
    return true;
}

std::string NotebookFeature::matlab_output(const MatlabSaid& e) const {
    std::string out;
    if (e.kind == MatlabSaid::kText) {
        out = "{\"output_type\": \"stream\", \"name\": \"stdout\", \"text\": ";
        json::quote(out, e.text);
        out += "}";
    } else if (e.kind == MatlabSaid::kError) {
        out = "{\"output_type\": \"error\", \"ename\": \"" + std::string(matlab_.matlab_dump().starts_with("octave") ? "Octave" : "MATLAB") + "\", \"evalue\": ";
        json::quote(out, e.text.substr(0, e.text.find('\n')));
        out += ", \"traceback\": [";
        bool any = false;
        for (const std::string_view line : str_split(e.text, '\n')) {
            if (std::exchange(any, true)) out += ", ";
            json::quote(out, line);
        }
        out += "]}";
    } else if (e.kind == MatlabSaid::kLive || e.kind == MatlabSaid::kFigure) {
        std::string png, title;
        if (!fs_read(e.text, &png, 64u << 20)) return {};
        fs_read(e.text.substr(0, e.text.size() - 4) + ".title", &title);
        out = "{\"output_type\": \"display_data\", \"data\": {\"image/png\": ";
        json::quote(out, to_base64(png));
        out += ", \"text/plain\": ";
        json::quote(out, title.empty() ? std::string("<Figure>") : "<Figure: " + title + ">");
        out += "}, \"metadata\": {}}";
    } else if (e.kind == MatlabSaid::kEnd && e.status == 130) {
        out = R"J({"output_type": "error", "ename": "MATLAB", "evalue": "Interrupted", "traceback": ["Interrupted (Ctrl+C)"]})J";
    }
    return out;
}

// What MATLAB said of a section it runs: into the model as a kernel's
// outputs are; at its end the next section waiting sent.
void NotebookFeature::matlab_said(u64 doc, u64 key, const MatlabSaid& e) {
    Doc* d = docs_.find_doc(doc);
    if (!d || !d->nb || d->nb->running.key != key) return;
    NotebookTab& nb = *d->nb;
    if (e.kind == MatlabSaid::kBegin) {
        nb.started = true;
        nb.began_ns = now_ns();
        nb.count = nb.count < 0 ? 1 : nb.count + 1;
        nb.outs.clear();
        nb.put_due = true;
    } else if (const std::string out = matlab_output(e); !out.empty()) {
        // (A figure still being drawn: shown now, and in its place what it is next.)
        nb.outs.add(out, e.kind == MatlabSaid::kLive || e.kind == MatlabSaid::kFigure ? e.text : std::string());
        nb.put_due = true;
    }
    if (e.kind == MatlabSaid::kEnd) {
        nb.costs[key].ran({static_cast<double>(now_ns() - nb.began_ns) / 1e6});  // (its time: MATLAB's memory is not looked at)
        put_running(*d, false);
        nb.running = {};
        if (nb.costs_doc) costs_shown(*d, false);
        if (e.status != 0) drop_waiting(*d);  // (as Jupyter: after an error, nothing more)
        matlab_.matlab_vars_stale();
        next(*d);
    }
    if (nb.put_due && nb.running.key && now_ns() >= nb.put_ns + kPutNs) put_running(*d, true, true);
    status_.redraw();
}

}  // namespace blit

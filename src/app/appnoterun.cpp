// Runnable cells in notes (appnoterun.hpp).
#include "appnoterun.hpp"

#include <SDL3/SDL_keycode.h>
#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <utility>

#include "appnotebook.hpp"
#include "appnotes.hpp"
#include "apppython.hpp"
#include "blitstate.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "jupyterspecs.hpp"
#include "kernel.hpp"
#include "literate.hpp"
#include "look.hpp"
#include "luakernel.hpp"
#include "mainqueue.hpp"
#include "matlabsession.hpp"
#include "missing.hpp"
#include "nativekernel.hpp"
#include "nbview.hpp"
#include "notebook.hpp"
#include "notefolders.hpp"
#include "notelinks.hpp"
#include "noteoutput.hpp"
#include "notesaid.hpp"
#include "pathwatch.hpp"
#include "picturelink.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "sha256.hpp"
#include "shell.hpp"
#include "shellkernel.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kPutNs = 250'000'000;    // a running cell's outputs: put in the note this often
constexpr u64 kSecond = 1'000'000'000;
constexpr u64 kMostText = 2u << 20;  // (a file larger than this: no marks, which are worked out after each edit)
constexpr size_t kNoCell = ~size_t{0};

void kernel_wake() { post_wake(Wake::kNotebook); }

// blit's cache's record of the Jupyter kernels chosen (NotebookFeature's
// too): by the notebook's path, or the note's with "#python" after it.
std::string choices_path() { return cache_dir().empty() ? std::string() : cache_dir() + "/notebook-kernels.json"; }

std::string file_name(const Doc& d) { return d.ed.path.empty() ? d.title : d.ed.path.substr(d.ed.path.find_last_of("/\\") + 1); }
std::string whole_path(const Doc& d) { return d.ed.path.empty() ? std::string() : full_path(d.ed.path); }

std::string took(u64 ns) {
    const double s = static_cast<double>(ns) / 1e9;
    char b[40];
    if (s < 0.1) std::snprintf(b, sizeof b, "%d ms", static_cast<int>(s * 1000 + 0.5));
    else if (s < 100) std::snprintf(b, sizeof b, "%.1f s", s);
    else std::snprintf(b, sizeof b, "%d min %d s", static_cast<int>(s) / 60, static_cast<int>(s) % 60);
    return b;
}

// A language as it is said.
std::string said_language(const std::string& kernel) {
    static const std::map<std::string, std::string> kSaid = {{"python", "Python"}, {"julia", "Julia"}, {"r", "R"}, {"javascript", "JavaScript"}, {"typescript", "TypeScript"}, {"cpp", "C++"},
                                                             {"c", "C"}, {"rust", "Rust"}, {"haskell", "Haskell"}, {"go", "Go"}, {"ruby", "Ruby"}, {"matlab", "MATLAB"}, {"lua", "Lua"}};
    const auto it = kSaid.find(kernel);
    return it == kSaid.end() ? kernel : it->second;
}

std::string in_a_line(std::string s) {
    std::ranges::replace(s, '\n', '|');
    return s;
}

constexpr u64 kMostHashed = 64u << 20;  // (a file a cell uses: a larger one by its size and time alone)
constexpr u32 kFileQuietMs = 100;

// What is in a file a cell uses, or a folder, as a word that is another once
// it changes; "-": there is none. A worker's call.
std::string file_hash(const std::string& path) {
    const int kind = fs_kind(path);
    if (!kind) return "-";
    const auto stamp = [](const std::string& p) {
        if (is_remote(p)) return std::to_string(fs_remote_stamp(p));
        struct stat st {};  // (the Mac's last_write_time has whole seconds)
        if (::stat(p.c_str(), &st)) return std::string("0");
#ifdef __APPLE__
        const timespec& when = st.st_mtimespec;
#else
        const timespec& when = st.st_mtim;
#endif
        return std::to_string(when.tv_sec) + "." + std::to_string(when.tv_nsec);
    };
    if (kind == 2) {
        std::string all;
        for (const FsEntry& e : fs_list(path)) all += e.name + "\n" + (e.dir ? "" : stamp(path + "/" + e.name)) + "\n";
        return "folder " + sha256_hex(all);
    }
    std::error_code ec;
    const u64 size = is_remote(path) ? 0 : std::filesystem::file_size(path, ec);
    std::string bytes;
    if (size > kMostHashed || !fs_read(path, &bytes, kMostHashed)) return std::to_string(size) + " " + stamp(path);
    return sha256_hex(bytes);
}

// Those blit runs by itself, with no Python and no Jupyter: a program of
// the note's own that keeps going (celltalk.hpp), or the MATLAB there is.
constexpr const char* kMatlab = "matlab";
bool a_program(const std::string& kernel) { return kernel == "bash" || kernel == "zsh" || kernel == "c" || kernel == "cpp" || kernel == "lua"; }
bool blits_own(const std::string& kernel) { return a_program(kernel) || kernel == kMatlab; }

}  // namespace

// A cell asked to run: its code as it was then, and what it has given.
struct NoteRunFeature::Run {
    u64 key = 0;
    std::string kernel, code;
    std::vector<std::string> files;  // it depends on
    bool files_read = false, reading = false;  // looked at again as its turn came; which is under way
    u64 batch = 0;       // those asked for together run one after another, whatever their kernels
    std::string hash;    // of its code and what it could depend on (note_run_hash)
    NotebookOutputs outs;
    bool clear_next = false;
    bool done = false, ok = false;
    bool one_step = false;  // what it gives cannot be put in the note as it comes without taking undo steps away: at its end, as a step of its own
    bool stopped = false;   // an interrupt was asked for
    bool due = false;       // more has come since it was last put there
    u64 began = 0, next_put = 0;
};

// A kernel of a note, for one language.
struct NoteRunFeature::Runner {
    std::string name;
    std::unique_ptr<Kernel> kernel;
    std::string why;           // (what it says before it has started)
    bool matlab = false;       // (in its place: the MATLAB blit keeps running, which every note, script and console shares)
    bool up() const { return kernel || matlab; }
    bool looking = false;      // (its Jupyter kernel, or the project's Python, is being looked for)
    std::string jupyter, jupyter_kernel, python;  // a Jupyter kernel's (NotebookTab's own), and the Python that starts it
    bool chosen_read = false;
    std::string what;          // "Python 3.13.1", "bash 5.2.21(1)-release"
    std::string lost;          // the machine whose connection it went with
    std::shared_ptr<Run> running;
    std::map<u64, std::string> ran;   // the code each cell last ran in it
    std::map<i64, u64> counts;        // which cell ran as [N]
    u64 values = 0, vars_doc = 0;
    u64 vars_asked = 0;  // (the last asked for, not answered yet)
    std::map<u64, InspectRemote::Done> parts;
};

struct NoteRunFeature::Note {
    std::vector<NotebookCell> cells;  // as last seen: each cell's kernel (kind), code and key
    std::map<std::string, Runner> runners;
    std::deque<std::shared_ptr<Run>> waiting;
    std::vector<std::shared_ptr<Run>> finishing;  // done, but for a picture still being written
    std::map<u64, std::pair<u64, bool>> took;     // how long a cell last ran (ns), and whether without an error
    std::map<u64, std::string> wrong;             // why one could not run
    std::set<std::string> silent;                 // the runs that ended well and gave nothing, by their hashes
    // The files its cells use, as written: a hash of what is in each ("" not known yet).
    struct File {
        std::string hash;
        std::unique_ptr<PathWatch> watch;
    };
    std::map<std::string, File> files;
    u32 reading = 0;
    enum Written : u8 { kWriting, kWritten, kFailed };
    std::map<std::string, Written> pictures;      // the files written for it, by name
    u64 keys = 0, batches = 0, gen = 0;           // (gen: another whenever what marks() says may be)
    u64 trouble = 0;                              // (how often a picture could not be written)
    // The marks, as of a revision and gen, the second they are of, the font.
    u64 marked_rev = ~0ull, marked_gen = ~0ull, marked_second = 0;
    u32 marked_font = ~0u;
    std::vector<GridNote> marks;
    std::vector<std::vector<u32>> mark_cells;
    std::vector<std::string> mark_texts;
};

// A note's cells as its text is now, each with its key.
struct NoteRunFeature::At {
    std::string text;
    std::vector<NoteRunCell> cells;
    std::vector<u64> keys;
    size_t find(u64 key) const {
        const auto it = std::ranges::find(keys, key);
        return it == keys.end() ? kNoCell : static_cast<size_t>(it - keys.begin());
    }
};

NoteRunFeature::NoteRunFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python, LayoutAccess& layout,
                               InputAccess& input, MatlabAccess& matlab, NotesFeature& notes, NotebookFeature& notebooks)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), python_(python), layout_(layout), input_(input), matlab_(matlab), notes_(notes),
      notebooks_(notebooks) {}
NoteRunFeature::~NoteRunFeature() = default;

Doc* NoteRunFeature::front() const {
    Doc* const d = docs_.front_doc();
    if (!d || d->nb || !d->has_own_text() || d->loading) return nullptr;
    return note_file(d->ed.path) || docs_.doc_language(*d) == "markdown" ? d : nullptr;
}
bool NoteRunFeature::here() const { return front() != nullptr; }

NoteRunFeature::Note* NoteRunFeature::known(u64 doc) const {
    const auto it = open_.find(doc);
    return it == open_.end() ? nullptr : it->second.get();
}
NoteRunFeature::Note& NoteRunFeature::note(Doc& d) {
    std::unique_ptr<Note>& n = open_[d.id];
    if (!n) {
        n = std::make_unique<Note>();
        if (StateDb* const db = blit_state(); db && !d.ed.path.empty())
            for (std::string& run : note_ran(*db, whole_path(d))) n->silent.insert(std::move(run));
    }
    return *n;
}

// The cells as the text is now, each the one it was (the same code, else the
// same place among its kernel's), or a new one.
NoteRunFeature::At NoteRunFeature::aligned(Doc& d, Note& n) const {
    At at;
    at.text = d.ed.buf.text(0, d.ed.buf.size());
    at.cells = note_run_cells(at.text, [&](const std::string& name) {
        const auto it = n.files.find(name);
        return it == n.files.end() ? std::string() : it->second.hash;
    });
    std::vector<NotebookCell> now(at.cells.size());
    for (size_t k = 0; k < now.size(); ++k) now[k].kind = at.cells[k].kernel, now[k].source = at.cells[k].code;
    const std::vector<CellMatch> match = notebook_match(now, n.cells);
    for (size_t k = 0; k < now.size(); ++k) {
        now[k].key = match[k].at >= 0 ? n.cells[static_cast<size_t>(match[k].at)].key : ++n.keys;
        at.keys.push_back(now[k].key);
    }
    n.cells = std::move(now);
    return at;
}

// What is in these files, read by a worker, `then` once it is known (false:
// they are on a machine that is not reached). From now on they are watched.
bool NoteRunFeature::read_files(Doc& d, Note& n, const std::vector<std::string>& names, std::function<void(Doc&, Note&)> then) {
    const std::string folder = d.ed.path.empty() ? workspace_.default_workdir() : parent_of(whole_path(d));
    std::vector<std::pair<std::string, std::string>> all;  // (each with its path)
    const char* const home = std::getenv("HOME");
    for (const std::string& name : names) {
        all.emplace_back(name, literate_path(name, folder, {}, home ? home : ""));
        Note::File& f = n.files[name];
        if (f.watch || is_remote(all.back().second)) continue;
        PathWatchSpec spec;
        spec.path = all.back().second, spec.quiet_ms = kFileQuietMs;
        spec.notify = [this, id = d.id, name, main = tasks_.main_queue().handle()] {
            main.post([this, id, name] {
                Doc* const x = docs_.find_doc(id);
                Note* const of = known(id);
                const auto it = of ? of->files.find(name) : std::map<std::string, Note::File>::iterator();
                if (!x || !of || it == of->files.end() || !it->second.watch) return;
                (void)it->second.watch->take();
                read_files(*x, *of, {name});
            });
        };
        f.watch = std::make_unique<PathWatch>(std::move(spec));
    }
    ++n.reading;
    auto work = [this, all = std::move(all), then = std::move(then), id = d.id](std::stop_token) -> std::function<void()> {
        std::map<std::string, std::string> now;
        for (const auto& [name, path] : all) now[name] = file_hash(path);
        return [this, now, then, id] {
            Doc* const x = docs_.find_doc(id);
            Note* const of = known(id);
            if (!x || !of) return;
            --of->reading;
            for (const auto& [name, hash] : now)
                if (std::exchange(of->files[name].hash, hash) != hash) ++of->gen;
            if (then) then(*x, *of);
            status_.redraw();
        };
    };
    if (!is_remote(folder)) return tasks_.job(std::move(work)), true;
    if (tasks_.remote_errand(std::move(work))) return true;
    --n.reading;
    return false;
}

// The cell the cursor is in, with what is saved under it.
size_t NoteRunFeature::cell_at_cursor(const Doc& d, const At& at) const {
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    for (size_t k = 0; k < at.cells.size(); ++k)
        if (line >= at.cells[k].cell.line && line < std::max(at.cells[k].end, at.cells[k].cell.end)) return k;
    return kNoCell;
}

std::string NoteRunFeature::kernel_at_cursor(Doc& d, Note& n) const {
    const At at = aligned(d, n);
    const size_t k = cell_at_cursor(d, at);
    return k == kNoCell ? std::string() : at.cells[k].kernel;
}

// ---------------------------------------------------------------- the commands

void NoteRunFeature::run(Do what) {
    Doc* const d = front();
    if (!d) return status_.notify("Not a Markdown file", 1);
    Note& n = note(*d);
    const At at = aligned(*d, n);
    if (at.cells.empty()) return status_.notify("The note has no code that can be run: a cell is a fenced block with its language (```python)", 1);
    const size_t here = cell_at_cursor(*d, at);
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    std::vector<size_t> some;
    switch (what) {
        case kNext:
        case kPrevious: return go_cell(*d, at, here, what == kNext ? 1 : -1);
        case kRun:
        case kRunStay:
        case kClear:
            if (here == kNoCell) return status_.notify("The cursor is in no cell that can be run", 1);
            some = {here};
            break;
        case kAll:
        case kClearAll:
            for (size_t k = 0; k < at.cells.size(); ++k)
                if (!at.cells[k].apart || what == kClearAll) some.push_back(k);
            if (some.empty()) return status_.notify("Each of the note's blocks is a part of another, or of a file: with the cursor in one, it runs by itself", 1);
            break;
        case kStale: {
            // (Decided once the files they use are known as they are now.)
            std::set<std::string> files;
            for (const NoteRunCell& c : at.cells) files.insert(c.files.begin(), c.files.end());
            if (files.empty()) return run_due(*d, n);
            if (!read_files(*d, n, {files.begin(), files.end()}, [this](Doc& x, Note& of) { run_due(x, of); })) run_due(*d, n);
            return;
        }
        case kAbove:
            for (size_t k = 0; k < at.cells.size() && at.cells[k].cell.line < line && k != here; ++k)
                if (!at.cells[k].apart) some.push_back(k);
            if (some.empty()) return status_.notify("No cell is above the cursor");
            break;
        case kBelow:
            for (size_t k = 0; k < at.cells.size(); ++k)
                if (k == here || (at.cells[k].cell.line >= line && !at.cells[k].apart)) some.push_back(k);
            if (some.empty()) return status_.notify("No cell is below the cursor");
            break;
    }
    if (what == kClear || what == kClearAll) return clear(*d, n, at, some);
    if (queue(*d, n, at, some) && what == kRun) go_cell(*d, at, here, 1);
}

// Those whose code, or what it depends on, is not what it was when they last
// ran well, and what they need that their kernel does not have.
void NoteRunFeature::run_due(Doc& d, Note& n) {
    const At at = aligned(d, n);
    std::vector<bool> done(at.cells.size()), live(at.cells.size());
    size_t all = 0;
    for (size_t k = 0; k < at.cells.size(); ++k) {
        const NoteRunCell& c = at.cells[k];
        const auto r = n.runners.find(c.kernel);
        const auto ran = r == n.runners.end() ? std::map<u64, std::string>::iterator() : r->second.ran.find(at.keys[k]);
        live[k] = r != n.runners.end() && r->second.kernel && ran != r->second.ran.end() && ran->second == c.code;
        done[k] = !n.wrong.contains(at.keys[k]) && (c.said.empty() ? n.silent.contains(c.now) : !c.stale && std::ranges::none_of(c.said, [](const NoteSaid& s) { return s.kind == NoteSaid::kError; }));
        if ((r != n.runners.end() && r->second.running && r->second.running->key == at.keys[k]) || std::ranges::any_of(n.waiting, [&](const auto& w) { return w->key == at.keys[k]; }))
            done[k] = live[k] = true;  // (it is on its way)
        all += !c.apart;
    }
    const std::vector<size_t> some = note_cells_due(at.cells, done, live);
    const size_t rest = all - some.size();
    if (some.empty()) return status_.notify("No cell needs to run: the code and what it uses are as they were");
    if (queue(d, n, at, some) && rest) status_.notify("Running " + std::to_string(some.size()) + (some.size() == 1 ? " cell; " : " cells; ") + std::to_string(rest) + (rest == 1 ? " is" : " are") + " as " + (rest == 1 ? "it was" : "they were"));
}

// To the first line of the next cell, or the one before; past the last one,
// the line after it.
void NoteRunFeature::go_cell(Doc& d, const At& at, size_t from, int way) {
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    size_t to = kNoCell;
    if (from != kNoCell) {
        to = way > 0 ? from + 1 : from - 1;  // (before the first: none)
    } else {
        for (size_t k = 0; k < at.cells.size(); ++k)
            if (way > 0 ? at.cells[k].cell.line > line && to == kNoCell : at.cells[k].cell.line < line) to = k;
    }
    if (to < at.cells.size()) return show_line(d, at.cells[to].cell.line + 1);
    if (way > 0 && from != kNoCell) return show_line(d, at.cells[from].end);
    status_.notify(way > 0 ? "No cell is below the cursor" : "No cell is above the cursor");
}

void NoteRunFeature::show_line(Doc& d, u64 line) {
    if (docs_.front_doc() != &d) docs_.show_doc(d.id);
    line = std::min(line, d.ed.buf.line_count() - 1);
    if (workspace_.config().modal) docs_.vim_attach();
    d.ed.move_to(d.ed.buf.line_start(line), false);
    docs_.cursor_shown();
    status_.redraw();
}

void NoteRunFeature::clear(Doc& d, Note& n, const At& at, const std::vector<size_t>& cells) {
    std::vector<TextChange> changes;
    u64 cursor = d.ed.cursor();
    for (const size_t k : cells) {
        NoteEdit e;
        if (!note_said_put(at.text, at.cells[k], {}, {}, {}, &e)) continue;
        changes.push_back({e.from, e.to, e.text});
        n.took.erase(at.keys[k]), n.wrong.erase(at.keys[k]);
    }
    if (changes.empty()) return status_.notify("There is no output to clear");
    for (size_t k = changes.size(); k-- > 0;)  // (the cursor stays by its text)
        if (cursor >= changes[k].to) cursor -= changes[k].to - changes[k].at;
        else if (cursor > changes[k].at) cursor = changes[k].at;
    docs_.front_changes(changes, {cursor});
    ++n.gen;
}

bool NoteRunFeature::queue(Doc& d, Note& n, const At& at, const std::vector<size_t>& cells) {
    if (std::string why; !workspace_.may_run(whole_path(d), &why)) return status_.notify(why, 1), false;
    for (const size_t k : cells)
        if (const std::string& wrong = at.cells[k].wrong; !wrong.empty()) return status_.notify("Not run: " + wrong, 1), false;
    const u64 batch = ++n.batches;
    for (const size_t k : cells) {
        const u64 key = at.keys[k];
        if (std::ranges::any_of(n.waiting, [&](const auto& w) { return w->key == key; })) continue;  // (it waits already)
        auto r = std::make_shared<Run>();
        r->key = key, r->kernel = at.cells[k].kernel, r->code = at.cells[k].code, r->files = at.cells[k].files, r->batch = batch;
        n.waiting.push_back(std::move(r));
        n.wrong.erase(key);
        Runner& of = n.runners[at.cells[k].kernel];
        of.name = at.cells[k].kernel;
    }
    ++n.gen;
    next(d, n);
    status_.redraw();
    return true;
}

// Those waiting whose turn it is, sent: each once its kernel is idle and
// what was asked for with it, before it, has run.
void NoteRunFeature::next(Doc& d, Note& n) {
    for (bool again = true; again;) {
        again = false;
        std::set<u64> held;
        std::set<std::string> busy;
        for (const auto& [name, r] : n.runners)
            if (r.running) held.insert(r.running->batch), busy.insert(name);
        for (size_t k = 0; k < n.waiting.size() && !again; ++k) {
            const std::shared_ptr<Run> run = n.waiting[k];
            const bool turn = !held.contains(run->batch) && !busy.contains(run->kernel);
            held.insert(run->batch), busy.insert(run->kernel);
            if (!turn) continue;
            if (!run->files.empty() && !std::exchange(run->files_read, true)) {  // (the files it uses, which a cell before it may have written)
                run->reading = true;
                run->reading = read_files(d, n, run->files, [this, run](Doc& x, Note& of) {
                    run->reading = false;
                    next(x, of);
                });
            }
            if (run->reading) continue;
            const size_t had = n.waiting.size();
            if (ready(d, n, n.runners[run->kernel])) n.waiting.erase(n.waiting.begin() + static_cast<std::ptrdiff_t>(k)), send(d, n, run);
            again = n.waiting.size() != had;  // (sent; or it cannot be, and those it was for are gone)
        }
    }
}

void NoteRunFeature::send(Doc& d, Note& n, const std::shared_ptr<Run>& run) {
    Runner& r = n.runners[run->kernel];
    // What it can depend on: the cells of its kernel above it, with the code
    // they ran with there (the text's, where they have not).
    const At at = aligned(d, n);
    const size_t here = at.find(run->key);
    if (here != kNoCell) {
        run->hash = note_run_hash(at.cells, here, [&](size_t c) -> const std::string& {
            if (c == here) return run->code;
            const auto of = n.runners.find(at.cells[c].kernel);
            if (of == n.runners.end()) return at.cells[c].code;
            const auto ran = of->second.ran.find(at.keys[c]);
            return ran == of->second.ran.end() ? at.cells[c].code : ran->second;
        }, [&](const std::string& name) {
            const std::string& hash = n.files[name].hash;
            return hash.empty() ? std::string("-") : hash;
        });
        for (const std::string& f : at.cells[here].files)
            if (n.files[f].hash == "-") status_.notify("The cell on line " + std::to_string(at.cells[here].cell.line + 1) + " uses " + f + ", which is neither a block of the note nor a file", 1);
    }
    r.ran[run->key] = run->code;
    run->began = now_ns();
    r.running = run;
    n.took.erase(run->key);
    ++n.gen;
    if (r.kernel) return r.kernel->run(run->key, run->code, 80, workspace_.config().python_autoreload);
    std::vector<std::string> codes;  // (those above it, for the functions they define)
    for (size_t c = 0; here != kNoCell && c < here; ++c)
        if (at.cells[c].kernel == run->kernel) {
            const auto ran = r.ran.find(at.keys[c]);
            if (ran != r.ran.end()) codes.push_back(ran->second);
            else if (!at.cells[c].apart) codes.push_back(at.cells[c].code);
        }
    matlab_.matlab_eval(matlab_cell(run->code, codes), [this, id = d.id, run](const MatlabSaid& e) { matlab_said(id, run, e); });
}

// Whether a kernel can be sent a cell now. One not started is; what must be
// known first (the project's Python, the kernel for a language) is looked
// for, and next() called again then.
bool NoteRunFeature::ready(Doc& d, Note& n, Runner& r) {
    if (r.matlab || (r.kernel && !r.kernel->ended())) return true;
    if (r.looking) return false;
    chosen_read(d, r);
    const std::string folder = d.ed.path.empty() ? workspace_.default_workdir() : parent_of(whole_path(d));
    const bool own = blits_own(r.name) && r.jupyter.empty();
    if (!own && !python_.python_known(folder)) {
        r.looking = true;
        python_.python_when(folder, [this, id = d.id, name = r.name] {
            Doc* const x = docs_.find_doc(id);
            Note* const open = known(id);
            if (!x || !open) return;
            open->runners[name].looking = false;
            next(*x, *open);
            status_.redraw();
        });
        return false;
    }
    if (!own && r.name != "python" && r.jupyter.empty()) return look_for_kernel(d, r), false;
    if (start(d, r)) return true;
    drop(n, r, "the kernel could not start");
    return false;
}

// The Jupyter kernel for a language, on a worker.
void NoteRunFeature::look_for_kernel(Doc& d, Runner& r) {
    r.looking = true;
    const std::string folder = d.ed.path.empty() ? workspace_.default_workdir() : parent_of(whole_path(d));
    const std::optional<PyFound> py = python_.python_known(folder);
    const std::string python = py ? py->command : std::string("python3");
    tasks_.job([this, folder, python, id = d.id, name = r.name](std::stop_token stop) -> std::function<void()> {
        std::string out;
        fs_run(folder, jupyter_specs_command(python), &out, 30000, stop);
        const JupyterSpecs specs = jupyter_specs_read(out, python);
        return [this, specs, id, name] {
            Doc* const x = docs_.find_doc(id);
            Note* const n = known(id);
            if (!x || !n) return;
            Runner& of = n->runners[name];
            of.looking = false;
            if (const JupyterSpec* const spec = jupyter_spec_for(specs, name)) {
                if (of.jupyter.empty()) of.jupyter = spec->name, of.python = spec->python;
            } else if (of.jupyter.empty()) {
                const std::string why = jupyter_spec_missing(specs, name);
                drop(*n, of, why);
                status_.notify("Not run: " + why, 1);
            }
            next(*x, *n);
            status_.redraw();
        };
    });
}

bool NoteRunFeature::start(Doc& d, Runner& r) {
    const std::string folder = d.ed.path.empty() ? workspace_.default_workdir() : parent_of(whole_path(d));
    std::string exports = project_env_exports(project_env(folder, 0).vars), err;
    auto k = std::make_unique<Kernel>();
    bool ok = false;
    if (r.name == kMatlab && r.jupyter.empty()) {
        r.matlab = ok = true;
        k.reset();
    } else if (a_program(r.name) && r.jupyter.empty()) {
        std::unique_ptr<CellTalk> talk;
        std::string command;
        if (r.name == "lua") {
            auto lua = std::make_unique<LuaTalk>(Kernel::talk_token());
            command = lua->command(is_remote(folder) ? std::string() : program_path());
            talk = std::move(lua);
        } else if (r.name == "c" || r.name == "cpp") {
            auto native = std::make_unique<NativeTalk>(Kernel::talk_token(), r.name == "cpp");
            command = native->command();
            talk = std::move(native);
        } else {
            talk = std::make_unique<ShellTalk>(Kernel::talk_token());
            command = ShellTalk::command(r.name == "zsh" ? "zsh" : "");
        }
        ok = k->start_talk(std::move(talk), command, folder, kernel_wake, &err, exports);
    } else {
        const std::optional<PyFound> py = python_.python_known(folder);
        std::string python = py ? py->command : std::string("python3");
        if (!r.jupyter.empty()) {
            if (!r.python.empty()) python = r.python;
            exports += "export BLIT_JUPYTER=" + sh_word(r.jupyter) + "; " + (r.jupyter_kernel.empty() ? std::string() : "export BLIT_JUPYTER_KERNEL=" + sh_word(r.jupyter_kernel) + "; ");
        }
        ok = k->start(python, folder, folder, kernel_wake, &err, exports, workspace_.config().python_kernel_wrap);
    }
    if (!ok) return status_.notify("The kernel for " + said_language(r.name) + " could not start: " + err, 2), false;
    r.kernel = std::move(k);
    r.what.clear(), r.lost.clear();
    r.ran.clear(), r.counts.clear(), r.vars_asked = 0;
    return true;
}

// Those waiting for a kernel let go of, and said why.
void NoteRunFeature::drop(Note& n, const Runner& r, const std::string& why) {
    std::erase_if(n.waiting, [&](const std::shared_ptr<Run>& w) {
        if (w->kernel != r.name) return false;
        if (!why.empty()) n.wrong[w->key] = why;
        return true;
    });
    ++n.gen;
}

void NoteRunFeature::interrupt() {
    Doc* const d = front();
    Note* const n = d ? known(d->id) : nullptr;
    if (!n) return status_.notify("The note has no kernel running");
    const std::string here = kernel_at_cursor(*d, *n);
    const auto it = n->runners.find(here);
    const bool one = it != n->runners.end() && it->second.running;
    bool any = false;
    for (auto& [name, r] : n->runners) {
        if (!r.running || (one && name != here)) continue;
        if (r.kernel) r.kernel->interrupt();
        else matlab_.matlab_interrupt();
        r.running->stopped = any = true;
    }
    if (!any && n->waiting.empty()) return status_.notify("No cell is running");
    if (one) std::erase_if(n->waiting, [&](const auto& w) { return w->kernel == here || w->batch == it->second.running->batch; });
    else n->waiting.clear();
    ++n->gen;
    status_.redraw();
}

void NoteRunFeature::restart() {
    Doc* const d = front();
    Note* const n = d ? known(d->id) : nullptr;
    if (!n || std::ranges::none_of(n->runners, [](const auto& r) { return r.second.up(); })) return status_.notify("The note has no kernel running");
    const std::string here = kernel_at_cursor(*d, *n);
    std::string said;
    for (auto& [name, r] : n->runners) {
        if (!r.up() || (!here.empty() && name != here)) continue;
        if (r.kernel) r.kernel->stop();
        else matlab_.matlab_restart();
        r.kernel.reset(), r.matlab = false;
        if (r.running) r.running->done = true, n->finishing.push_back(std::exchange(r.running, nullptr));
        drop(*n, r, {});
        for (auto& [id, done] : std::exchange(r.parts, {})) done({}, "the kernel has stopped");
        if (start(*d, r)) said += (said.empty() ? "" : ", ") + said_language(name);
    }
    if (said.empty()) return status_.notify("No kernel runs for " + said_language(here) + " here");
    finish(*d, *n);
    status_.notify("Restarted: " + said + ". Nothing is defined there now");
    status_.redraw();
}

void NoteRunFeature::variables() {
    Doc* const d = front();
    if (!d) return status_.notify("Not a Markdown file", 1);
    Note& n = note(*d);
    std::string name = kernel_at_cursor(*d, n);
    if (name.empty())  // (in none: the one there is)
        for (const auto& [k, r] : n.runners)
            if (r.up()) name = k;
    const auto it = n.runners.find(name);
    if (it == n.runners.end() || !it->second.up()) return status_.notify(name.empty() ? "The note has no kernel running" : "No kernel runs for " + said_language(name) + " here: run a cell first");
    Runner& r = it->second;
    if (r.matlab) return matlab_.matlab_workspace();  // (a panel of its own)
    r.kernel->variables(r.vars_asked = ++r.values);
    if (const Doc* const there = r.vars_doc ? docs_.find_doc(r.vars_doc) : nullptr; there && there->table) {  // (open already: to the front)
        if (layout_.tab_split(r.vars_doc) == input_.keys_split()) layout_.tab_shown_there(r.vars_doc);
    } else {
        r.vars_doc = 0;
    }
}

void NoteRunFeature::variables_shown(Doc& d, Runner& r, const std::string& json_line) {
    json::Doc doc;
    if (doc.parse(json_line) && doc.root()["error"].exists()) return status_.notify(std::string(doc.root()["error"].str()), 1);
    auto enter = [this, of = d.id, name = r.name](const std::string& var) {  // (its value)
        Note* const n = known(of);
        const auto it = n ? n->runners.find(name) : std::map<std::string, Runner>::iterator();
        if (!n || it == n->runners.end() || !it->second.kernel || it->second.kernel->ended()) return status_.notify("The kernel has stopped", 1);
        if (a_program(name)) return;  // (the table has it)
        it->second.kernel->value(++it->second.values, var);
        status_.notify("Working out " + var + "\xE2\x80\xA6");
    };
    r.vars_doc = notebooks_.variables_shown(file_name(d) + ", " + said_language(r.name), json_line, r.vars_doc, std::move(enter));
}

// ---------------------------------------------------------------- which kernel

void NoteRunFeature::chosen_read(const Doc& d, Runner& r) const {
    if (std::exchange(r.chosen_read, true) || d.ed.path.empty()) return;
    std::string text;
    json::Doc doc;
    if (!fs_read(choices_path(), &text) || !doc.parse(text)) return;
    const json::Value v = doc.root()[whole_path(d) + "#" + r.name];
    r.jupyter = std::string(v["jupyter"].str());
    r.jupyter_kernel = std::string(v["kernel"].str());
    r.python = std::string(v["python"].str());
}

void NoteRunFeature::chosen_keep(const Doc& d, const Runner& r) const {
    const std::string path = choices_path();
    if (path.empty() || d.ed.path.empty()) return;
    std::string text;
    json::Doc doc;
    std::map<std::string, std::string> all;
    if (fs_read(path, &text) && doc.parse(text))
        for (const json::Value v : doc.root()) json::dump(all[std::string(v.key())], v);
    const std::string key = whole_path(d) + "#" + r.name;
    json::Writer own;
    own.begin_object().key("jupyter").value(r.jupyter).key("kernel").value(r.jupyter_kernel).key("python").value(r.python).end_object();
    if (r.jupyter.empty()) all.erase(key);
    else all[key] = own.out;
    json::Writer w;
    w.begin_object();
    for (const auto& [k, v] : all) w.key(k).raw(v);
    w.end_object();
    std::string err;
    (void)fs_mkdirs(cache_dir(), &err);  // (what is made in it says if this failed)
    (void)fs_write(path, w.out + "\n", &err);  // (remembered for the next time only)
}

void NoteRunFeature::choose_kernel() {
    Doc* const d = front();
    if (!d) return status_.notify("Not a Markdown file", 1);
    Note& n = note(*d);
    const std::string name = kernel_at_cursor(*d, n);
    if (name.empty()) return status_.notify("Put the cursor in a cell: the kernel is chosen for its language", 1);
    const std::string folder = d->ed.path.empty() ? workspace_.default_workdir() : parent_of(whole_path(*d));
    const std::optional<PyFound> py = python_.python_known(folder);
    const std::string python = py ? py->command : std::string("python3");
    status_.notify("Looking for the Jupyter kernels\xE2\x80\xA6");
    tasks_.job([this, folder, python, name, id = d->id](std::stop_token stop) -> std::function<void()> {
        std::string out;
        fs_run(folder, jupyter_specs_command(python), &out, 30000, stop);
        const JupyterSpecs specs = jupyter_specs_read(out, python);
        return [this, specs, name, id] {
            status_.unnotify("Looking for the Jupyter kernels\xE2\x80\xA6");
            Doc* const x = docs_.find_doc(id);
            if (!x || !known(id)) return;
            std::vector<std::string> items;
            std::vector<JupyterSpec> of;
            if (name == "python" || blits_own(name)) {
                items.push_back("blit's kernel \xC2\xB7 " + (name == "python" ? "the project's Python" : name == "c" || name == "cpp" ? "a " + said_language(name) + " compiler" : name == "bash" || name == "zsh" ? name : said_language(name)));
                of.emplace_back();
            }
            for (const bool own : {true, false})  // (its language's first)
                for (const JupyterSpec& s : specs.all)
                    if ((note_kernel(s.language) == name) == own) {
                        items.push_back(s.name + " \xC2\xB7 " + s.title + (s.language.empty() ? "" : " (" + s.language + ")"));
                        of.push_back(s);
                    }
            items.emplace_back("A Jupyter server\xE2\x80\xA6");
            const auto use = [this, id, name](const std::string& jupyter, const std::string& kernel, const std::string& by) {
                Doc* const y = docs_.find_doc(id);
                Note* const note = known(id);
                if (!y || !note) return;
                Runner& r = note->runners[name];
                r.name = name, r.chosen_read = true;
                r.jupyter = jupyter, r.jupyter_kernel = kernel, r.python = by;
                chosen_keep(*y, r);
                if (r.kernel) r.kernel->stop();
                r.kernel.reset(), r.matlab = false;
                if (r.running) r.running->done = true, note->finishing.push_back(std::exchange(r.running, nullptr));
                drop(*note, r, {});
                finish(*y, *note);
                status_.notify(said_language(name) + " cells run in " + (jupyter.empty() ? std::string("blit's kernel") : jupyter.starts_with("http") ? "a kernel on the Jupyter server" : "Jupyter's " + jupyter + " kernel"));
                status_.redraw();
            };
            status_.choose("Kernel for the " + said_language(name) + " cells of " + file_name(*x), std::move(items), [this, of, use](int i) {
                if (i < 0) return;
                if (static_cast<size_t>(i) < of.size()) return use(of[static_cast<size_t>(i)].name, {}, of[static_cast<size_t>(i)].python);
                status_.ask("Jupyter server (its URL with its token: http://host:8888/?token=\xE2\x80\xA6)", {}, [this, use](const std::string& url) {
                    if (url.empty()) return;
                    status_.ask("Its kernel (a kernelspec's name there; empty: the server's default)", {}, [use, url](const std::string& kernel) { use(url, kernel, {}); });
                }, AskKeep::kNever);
            });
        };
    });
}

// ---------------------------------------------------------------- what the kernels say

void NoteRunFeature::sync() {
    for (const auto& [id, n] : open_) {
        Doc* const d = docs_.find_doc(id);
        if (!d) continue;
        std::vector<std::string> names;  // (what is heard may change the runners there are)
        for (const auto& [name, r] : n->runners)
            if (r.kernel) names.push_back(name);
        for (const std::string& name : names) heard(*d, *n, n->runners[name]);
    }
}

void NoteRunFeature::heard(Doc& d, Note& n, Runner& r) {
    const std::vector<Kernel::Event> events = r.kernel->poll();
    if (events.empty()) return;
    for (const Kernel::Event& e : events) event(d, n, r, e);
    if (r.kernel && r.kernel->ended()) r.kernel.reset();  // (started again when a cell next runs)
    heard_all(d, n);
}

// Once what was heard is taken in: what is done put in the note, what waits sent.
void NoteRunFeature::heard_all(Doc& d, Note& n) {
    ++n.gen;
    finish(d, n);
    next(d, n);
    status_.redraw();
}

// It could not be started, or there is none: said, and what the cell gave
// before stays.
void NoteRunFeature::no_matlab(Doc& d, Note& n, Runner& r) {
    const std::string why = std::exchange(r.why, {});
    n.wrong[std::exchange(r.running, nullptr)->key] = why.substr(0, std::min(why.find(" ("), why.find('\n')));
    r.matlab = false;
    status_.notify("Not run: " + why, 1);
    drop(n, r, "not run");
    heard_all(d, n);
}

// What MATLAB said of a cell it was sent.
void NoteRunFeature::matlab_said(u64 doc, const std::shared_ptr<Run>& run, const MatlabSaid& e) {
    Doc* const d = docs_.find_doc(doc);
    Note* const n = known(doc);
    Runner* const r = n && n->runners.contains(run->kernel) ? &n->runners[run->kernel] : nullptr;
    if (!d || !r || r->running != run) return;  // (its tab has closed, or MATLAB was started again)
    if (e.kind == MatlabSaid::kBegin) r->what = matlab_.matlab_dump().starts_with("octave") ? "Octave" : "MATLAB";
    if (r->what.empty() && e.kind == MatlabSaid::kError) r->why = e.text;
    else if (const std::string out = notebooks_.matlab_output(e); !out.empty()) {
        // (A figure still being drawn: shown now, and in its place what it is next.)
        if (run->outs.add(out, e.kind == MatlabSaid::kLive || e.kind == MatlabSaid::kFigure ? e.text : std::string())) run->due = true;
    }
    if (e.kind == MatlabSaid::kEnd) {
        if (e.status != 0 && r->what.empty()) return no_matlab(*d, *n, *r);
        Kernel::Event done;
        done.kind = Kernel::Event::kDone, done.cell = run->key, done.flag = e.status == 0;
        event(*d, *n, *r, done);
        matlab_.matlab_vars_stale();
    }
    heard_all(*d, *n);
}

void NoteRunFeature::event(Doc& d, Note& n, Runner& r, const Kernel::Event& e) {
    const std::shared_ptr<Run> run = r.running && e.cell == r.running->key ? r.running : nullptr;
    switch (e.kind) {
        case Kernel::Event::kReady: {
            const std::string version = e.text.substr(0, e.text.find('\n'));
            r.what = a_program(r.name) && r.jupyter.empty() ? version : r.jupyter.empty() ? "Python " + version : version;
            break;
        }
        case Kernel::Event::kStart:
            if (run && e.count >= 0) r.counts[e.count] = run->key;
            break;
        case Kernel::Event::kOutput:
            if (!run) break;
            if (std::exchange(run->clear_next, false)) run->outs.clear();
            if (run->outs.add(e.text)) run->due = true;
            break;
        case Kernel::Event::kClear:
            if (!run) break;
            if (e.flag) run->clear_next = true;
            else run->outs.clear(), run->due = true;
            break;
        case Kernel::Event::kValue: {
            if (e.cell == r.vars_asked) r.vars_asked = 0;
            if (e.text.find("\"vars\": true") != std::string::npos) {
                variables_shown(d, r, e.text);
                break;
            }
            KernelValues from;
            from.path = d.ed.path;
            from.ask = r.kernel->asker();
            from.parts = &r.parts;
            from.fetch = [this, id = d.id, name = r.name](u64 of, int y0, int y1, int x0, int x1, int step, InspectRemote::Done done) {
                Note* const m = known(id);
                Runner* const at = m && m->runners.contains(name) ? &m->runners[name] : nullptr;
                if (!at || !at->kernel || at->kernel->ended()) return done({}, "the kernel has stopped");
                at->kernel->picture_part(++at->values, of, y0, y1, x0, x1, step);
                at->parts[at->values] = std::move(done);
            };
            notebooks_.value_shown(from, e.text);
            break;
        }
        case Kernel::Event::kDone: {
            if (!run) break;
            if (e.count >= 0) r.counts[e.count] = run->key;
            run->done = true, run->ok = e.flag;
            if (!e.flag && run->stopped) n.wrong[run->key] = "interrupted";
            r.running = nullptr;
            n.took[run->key] = {now_ns() - run->began, e.flag};
            n.finishing.push_back(run);
            if (e.flag && run->outs.empty() && !run->hash.empty() && n.silent.insert(run->hash).second && !d.ed.path.empty())
                if (StateDb* const db = blit_state()) note_ran_keep(*db, whole_path(d), run->hash);
            if (!e.flag) std::erase_if(n.waiting, [&](const auto& w) { return w->batch == run->batch || w->kernel == run->kernel; });  // (as Jupyter: after an error, nothing more)
            if (r.vars_doc && panels_.tab_open(r.vars_doc)) r.kernel->variables(r.vars_asked = ++r.values);  // (its variables' tab, as they are now)
            else r.vars_doc = 0;
            break;
        }
        case Kernel::Event::kEnded: ended(d, n, r, e.text, e.flag); break;
    }
}

// What those that have ended gave, put in the note, each once its pictures are written.
void NoteRunFeature::finish(Doc& d, Note& n) {
    std::erase_if(n.finishing, [&](const std::shared_ptr<Run>& f) { return put(d, n, *f); });
}

// A kernel gone without being asked to: said, with the last line of what it
// wrote as errors, and on the cell it was running.
void NoteRunFeature::ended(Doc& d, Note& n, Runner& r, const std::string& text, bool lost) {
    std::string host, there, why(str_trim(text));
    split_remote(d.ed.path, &host, &there);
    std::string last = why.substr(why.rfind('\n') == std::string::npos ? 0 : why.rfind('\n') + 1);
    if (const std::string program = shell_not_found(why); !program.empty()) last = not_installed(program, host);
    if (lost && !host.empty()) r.lost = host, last = "the connection to " + host + " was lost";
    const std::string said = "The kernel for " + said_language(r.name) + " has stopped" + (last.empty() ? "" : ": " + last);
    status_.notify(said, r.running || !last.empty() ? 2 : 1, why.find('\n') == std::string::npos ? std::string() : said + "\n" + why);
    for (auto& [id, done] : std::exchange(r.parts, {})) done({}, "the kernel has stopped");
    r.ran.clear(), r.counts.clear(), r.vars_asked = 0;
    if (r.running && r.what.empty() && r.running->outs.empty()) {  // (it never started: what the cell gave before stays)
        n.wrong[std::exchange(r.running, nullptr)->key] = last.empty() ? "the kernel could not start" : last;
    } else if (r.running) {
        n.wrong[r.running->key] = "the kernel stopped";
        r.running->done = true;
        n.finishing.push_back(std::exchange(r.running, nullptr));
    }
    drop(n, r, last.empty() ? "the kernel stopped" : last);
}

// ---------------------------------------------------------------- what a cell gave, saved

// A run's outputs so far put in the note under its cell. False: once a
// picture of them has been written.
bool NoteRunFeature::put(Doc& d, Note& n, Run& run) {
    const u64 now = now_ns();
    run.due = false;
    const At at = aligned(d, n);
    const size_t k = at.find(run.key);
    if (k == kNoCell) return true;  // (its cell has gone)
    bool wiki = false, waits = false;
    const std::string into = d.ed.path.empty() ? std::string() : notes_.pictures_folder(whole_path(d), &wiki);
    std::set<std::string> names;
    const NbKeepFn keep = [&](std::string_view bytes, std::string_view kind) -> std::string {
        if (into.empty()) return {};
        const std::string name = note_said_picture(run.hash, bytes, kind);
        const auto [it, fresh] = n.pictures.try_emplace(name, Note::kWriting);
        if (fresh) {
            const std::string path = into + "/" + name;
            auto work = [this, path, into, name, id = d.id, all = std::string(bytes)](std::stop_token) -> std::function<void()> {
                std::string why;
                const bool ok = fs_kind(path) == 1 || (fs_mkdirs(into, &why) && fs_write(path, all, &why));
                return [this, id, name, ok, why] {
                    Note* const of = known(id);
                    Doc* const x = docs_.find_doc(id);
                    if (!of || !x) return;
                    of->pictures[name] = ok ? Note::kWritten : Note::kFailed;
                    if (!ok && !of->trouble++) status_.notify("A picture was not saved: " + why, 2);
                    finish(*x, *of);
                    status_.redraw();
                };
            };
            if (!is_remote(path)) tasks_.job(std::move(work));
            else if (!tasks_.remote_errand(std::move(work))) it->second = Note::kFailed;
        }
        waits |= it->second == Note::kWriting;
        return it->second == Note::kFailed ? std::string() : into + "/" + name;
    };
    const auto runner = n.runners.find(run.kernel);
    const auto nth = [&](i64 count) -> u32 {
        const auto it = runner->second.counts.find(count);
        const size_t c = it == runner->second.counts.end() ? kNoCell : at.find(it->second);
        return c == kNoCell ? 0 : at.cells[c].nth;
    };
    const std::vector<NoteSaid> said = note_said(nb_outputs(run.outs.list(), keep), nth);
    if (waits) return false;
    const auto link = [&](const std::string& name, u32 width) {
        return wiki ? "![[" + name + (width ? "|" + std::to_string(width) : "") + "]]" : picture_link(name);
    };
    NoteEdit e;
    if (note_said_put(at.text, at.cells[k], said, run.hash, link, &e)) {
        if (!run.one_step) run.one_step = d.ed.remote_cuts(e.from, e.to - e.from);
        if (run.one_step && !run.done) return true;
        for (const NoteSaid& was : at.cells[k].said)
            if (was.kind == NoteSaid::kPicture) n.pictures.try_emplace(was.text, Note::kWritten);
        if (run.one_step) edit(d, e.from, e.to, e.text);
        else d.ed.apply_remote(e.from, e.to - e.from, e.text);
        ++n.gen;
        status_.redraw();
    }
    run.next_put = now_ns() + std::max(kPutNs, (now_ns() - now) * 10);  // (a long output, less often)
    return true;
}

// An undo step of its own; the cursor and what is selected stay by their text.
void NoteRunFeature::edit(Doc& d, u64 from, u64 to, const std::string& text) {
    u64 cursor = d.ed.cursor(), anchor = d.ed.anchor();
    const auto move = [&](u64& p) {
        if (p >= to) p = p - (to - from) + text.size();
        else if (p > from) p = from;
    };
    move(cursor), move(anchor);
    if (!d.ed.replace(from, to, text)) return;
    d.ed.move_to(anchor, false);
    if (cursor != anchor) d.ed.move_to(cursor, true);
}

int NoteRunFeature::wait_ms() const {
    int wait = -1;
    const u64 now = now_ns();
    const auto at = [&](u64 when) {
        const int ms = when > now ? static_cast<int>((when - now + 999'999) / 1'000'000) : 0;
        if (wait < 0 || ms < wait) wait = ms;
    };
    for (const auto& [id, n] : open_)
        for (const auto& [name, r] : n->runners)
            if (r.running) {
                if (r.running->due) at(r.running->next_put);
                at(r.running->began + ((now - r.running->began) / kSecond + 1) * kSecond);  // (how long it has run is said)
            }
    return wait;
}

void NoteRunFeature::tick() {
    const u64 now = now_ns();
    for (const auto& [id, n] : open_)
        for (auto& [name, r] : n->runners) {
            if (!r.running) continue;
            if ((now - r.running->began) / kSecond != n->marked_second) status_.redraw();
            Doc* const d = r.running->due && now >= r.running->next_put ? docs_.find_doc(id) : nullptr;
            if (!d) continue;
            const std::shared_ptr<Run> run = r.running;
            if (!put(*d, *n, *run)) run->due = true, run->next_put = now + kPutNs;  // (a picture of it is being written)
        }
}

// Its tab closed: its kernels end. The pictures that were its cells', and
// that neither it (as its file is now) nor any other note has, are deleted.
void NoteRunFeature::forget(u64 doc) {
    const auto it = open_.find(doc);
    if (it == open_.end()) return;
    const std::unique_ptr<Note> n = std::move(it->second);
    open_.erase(it);
    for (auto& [name, r] : n->runners) {
        if (r.kernel) r.kernel->stop();
        else if (r.matlab && r.running) matlab_.matlab_interrupt();  // (what it was running; it goes on, being others' too)
        for (auto& [id, done] : std::exchange(r.parts, {})) done({}, "the kernel has stopped");
    }
    const Doc* const d = docs_.find_doc(doc);
    bool wiki = false;
    const std::string path = d ? whole_path(*d) : std::string(), into = path.empty() ? path : notes_.pictures_folder(path, &wiki);
    std::vector<std::string> names;
    for (const auto& [name, state] : n->pictures)
        if (state == Note::kWritten) names.push_back(name);
    if (names.empty() || into.empty() || is_remote(path)) return;
    const auto remove = [this, into](const std::vector<std::string>& gone) {
        if (gone.empty()) return;
        tasks_.job([into, gone](std::stop_token) -> std::function<void()> {
            std::error_code ec;
            for (const std::string& name : gone) std::filesystem::remove(into + "/" + name, ec);  // (one that stays is one more file)
            return {};
        });
    };
    tasks_.job([this, path, names, wiki, remove](std::stop_token) -> std::function<void()> {
        std::string text;
        if (!fs_read(path, &text, 64u << 20)) return {};
        std::vector<std::string> gone;
        for (const std::string& name : names)
            if (text.find(name) == std::string::npos) gone.push_back(name);
        if (gone.empty()) return {};
        return [this, gone, wiki, remove, path] {
            for (Doc* const o : docs_.open_docs())
                if (whole_path(*o) == path) return;  // (open again)
            if (!wiki) return remove(gone);
            notes_.unnamed(gone, remove);
        };
    });
}

// ---------------------------------------------------------------- keys, links

bool NoteRunFeature::key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    const SDL_Keymod mods = k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT);
    const bool stay = mods && (!(mods & ~SDL_KMOD_CTRL) || !(mods & ~SDL_KMOD_GUI)), go = mods && !(mods & ~SDL_KMOD_SHIFT);
    if ((!stay && !go) || input_.keys_taken_elsewhere() || (workspace_.config().modal && input_.vim_command_line())) return false;
    Doc* const d = front();
    if (!d || d->ed.path.empty() || notes_.inside(whole_path(*d)).empty()) return false;
    if (cell_at_cursor(*d, aligned(*d, note(*d))) == kNoCell) return false;
    run(go ? kRun : kRunStay);
    return true;
}

void NoteRunFeature::go(u64 doc, const std::string& link, u64 line) {
    Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    if (!link.starts_with("cell:")) return notebooks_.trace_go(doc, link);
    const At at = aligned(*d, note(*d));
    const size_t colon = link.rfind(':');
    const u32 nth = static_cast<u32>(std::strtoul(link.c_str() + 5, nullptr, 10)), n = static_cast<u32>(std::strtoul(link.c_str() + colon + 1, nullptr, 10));
    std::string kernel;
    for (const NoteRunCell& c : at.cells)
        if (line >= c.cell.line && line < c.end) kernel = c.kernel;
    for (const NoteRunCell& c : at.cells)
        if (c.kernel == kernel && c.nth == nth) return show_line(*d, c.note_line(std::max(n, 1u) - 1));
    status_.notify("That cell is not in the note any more");
}

// ---------------------------------------------------------------- what is on show

void NoteRunFeature::marks(FrameDesc& fd, Font& font) {
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* const d = docs_.find_doc(g.doc);
        if (!d || d->nb || !d->has_own_text() || d->loading || d->ed.buf.size() > kMostText || (!note_file(d->ed.path) && !known(d->id))) continue;
        Note& n = note(*d);
        const u64 now = now_ns();
        u64 second = 0;
        for (const auto& [name, r] : n.runners)
            if (r.running) second = (now - r.running->began) / kSecond;
        if (n.marked_rev != d->ed.revision() || n.marked_gen != n.gen || n.marked_second != second || n.marked_font != font.generation()) {
            n.marks.clear(), n.mark_cells.clear(), n.mark_texts.clear();
            const At at = aligned(*d, n);
            std::set<std::string> unread;  // (the files they use, looked at the first time they are on show)
            for (const NoteRunCell& c : at.cells)
                for (const std::string& f : c.files)
                    if (!n.files.contains(f)) unread.insert(f);
            if (!unread.empty()) read_files(*d, n, {unread.begin(), unread.end()});
            for (size_t k = 0; k < at.cells.size(); ++k) {
                const u64 key = at.keys[k];
                const auto runner = n.runners.find(at.cells[k].kernel);
                const bool running = runner != n.runners.end() && runner->second.running && runner->second.running->key == key;
                std::string said;
                Ink ink = ink::kMuted;
                if (running) {
                    const u64 for_s = (now - runner->second.running->began) / kSecond;
                    said = std::string("\xE2\x97\x8F ") + (runner->second.what.empty() ? "starting" : "running") + (for_s ? " " + std::to_string(for_s) + " s" : "\xE2\x80\xA6");
                    ink = ink::kAccent;
                } else if (std::ranges::any_of(n.waiting, [&](const auto& w) { return w->key == key; })) {
                    said = runner != n.runners.end() && runner->second.looking ? "\xE2\x97\x8B looking for its kernel\xE2\x80\xA6" : "\xE2\x97\x8B waiting";
                } else if (const auto wrong = n.wrong.find(key); wrong != n.wrong.end()) {
                    said = "\xE2\x9C\x97 " + wrong->second, ink = ink::kWarning;
                } else if (!at.cells[k].wrong.empty()) {
                    said = "\xE2\x9C\x97 " + at.cells[k].wrong, ink = ink::kWarning;
                } else if (at.cells[k].stale) {
                    said = "\xE2\x9F\xB3 out of date", ink = ink::kWarning;
                } else if (const auto t = n.took.find(key); t != n.took.end()) {
                    said = (t->second.second ? "\xE2\x9C\x93 " : "\xE2\x9C\x97 ") + took(t->second.first);
                    if (!t->second.second) ink = ink::kError;
                }
                if (said.empty()) continue;
                const u64 line = at.cells[k].cell.line;
                TextBox box;
                box.resize(std::min<u32>(width_of(said), 160), 1);
                box.put(font, 0, 0, said, ink.ink, ink.style);
                n.mark_cells.push_back(std::move(box.cells));
                n.mark_texts.push_back(std::to_string(line + 1) + ": " + said.substr(4));
                n.marks.push_back({line, d->ed.col_between(d->ed.buf.line_start(line), d->ed.line_end(line)) + 3, nullptr, static_cast<u32>(n.mark_cells.back().size())});
            }
            for (size_t k = 0; k < n.marks.size(); ++k) n.marks[k].cells = n.mark_cells[k].data();
            n.marked_rev = d->ed.revision(), n.marked_gen = n.gen, n.marked_second = second, n.marked_font = font.generation();
        }
        if (n.marks.empty()) continue;
        std::vector<GridNote>& all = marks_[vi];
        all.assign(g.notes.begin(), g.notes.end());
        for (GridNote m : n.marks) {
            if (g.wrap_cols) m.count = std::min(m.count, g.wrap_cols - std::min(g.wrap_cols, m.col));  // (not over the scroll bar)
            if (m.count && std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.line == m.line; })) all.push_back(m);
        }
        g.notes = all;
    }
}

std::string NoteRunFeature::status(const Doc& d, bool* lost) const {
    const Note* const n = known(d.id);
    std::string out;
    if (!n) return out;
    for (const auto& [name, r] : n->runners) {
        std::string one;
        if (!r.lost.empty()) one = "kernel lost with " + r.lost, *lost = true;
        else if (!r.up()) continue;
        else if (r.what.empty()) one = said_language(name) + " starting\xE2\x80\xA6";
        else one = (r.jupyter.empty() ? std::string(str_trim(r.what.substr(0, r.what.find('(')))) : said_language(name)) + (r.jupyter.empty() ? "" : r.jupyter.starts_with("http") ? " on the server" : "") + (r.running ? " \xC2\xB7 busy" : " \xC2\xB7 idle");
        out += (out.empty() ? "" : ", ") + one;
    }
    return out;
}

// For the tests: the cells of the note in front, a line each ("4 python1
// idle fresh: ✓ ..."); its kernels; the marks on show.
std::string NoteRunFeature::dump(const std::string& what) {
    Doc* const d = front();
    if (!d) return "not a note";
    Note& n = note(*d);
    std::string out;
    if (what == "marks") {
        for (const std::string& m : n.mark_texts) out += m + "\n";
    } else if (what == "kernels") {
        for (const auto& [name, r] : n.runners)
            out += name + " " + (r.kernel ? std::to_string(r.kernel->pid()) : r.matlab ? "session" : "none") + (r.running ? " busy" : " idle") + (r.what.empty() ? "" : " " + r.what) + (r.jupyter.empty() ? "" : " jupyter:" + r.jupyter) + "\n";
    } else {
        const At at = aligned(*d, n);
        for (size_t k = 0; k < at.cells.size(); ++k) {
            const NoteRunCell& c = at.cells[k];
            out += std::to_string(c.cell.line + 1) + " " + c.kernel + std::to_string(c.nth) + (c.said.empty() ? " none" : c.stale ? " stale" : " fresh");
            for (const NoteSaid& s : c.said) out += std::string(" ") + "TEMP"[s.kind] + ":" + in_a_line(s.text);
            out += "\n";
        }
    }
    return out;
}

bool NoteRunFeature::started() {
    sync();
    tick();
    return std::ranges::any_of(open_, [](const auto& o) { return std::ranges::any_of(o.second->runners, [](const auto& r) { return r.second.running && !r.second.running->outs.empty(); }); });
}

bool NoteRunFeature::settled() {
    sync();
    tick();
    return std::ranges::all_of(open_, [](const auto& o) {
        const Note& n = *o.second;
        return n.waiting.empty() && n.finishing.empty() && !n.reading && std::ranges::none_of(n.pictures, [](const auto& p) { return p.second == Note::kWriting; }) &&
               std::ranges::none_of(n.runners, [](const auto& r) { return r.second.running || r.second.looking || (r.second.kernel && r.second.vars_asked); });
    });
}

}  // namespace blit

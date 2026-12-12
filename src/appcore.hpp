#pragma once
// AppCore: the narrow part of the App a feature talks to. A feature that
// is its own class (appulp.hpp, appspice.hpp, appwokwi.hpp,
// appmutation.hpp, appkicad.hpp...) owns its state and its methods and
// reaches the rest of blit only through this: what the user is told, the
// settings, the folders worked in, the file in front, running a command or
// a program, opening a page, a file, a table or the waves, a view of its
// own in a tab, a choice or a question, the build's problems, the board
// being debugged, work on a worker and the main thread's queue. It does
// not include app.hpp, so a change to App rebuilds none of them, and
// none of them can read or write another feature's state.
//
// App lends it (App::Lent, appcore.cpp), as App::DebugUi lends the
// debugger its Debugger::Host. Calls are from the main thread; a worker
// posts to main_queue().
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

class MainQueue;
class TableSource;
struct Config;
struct FileCoverage;
struct SyntaxStructure;
struct Svd;
struct BuildTask;
struct BuildProblem;

// A hit a results tab shows (appresults.cpp), and what a search's hits are
// replaced with.
struct ResultHit {
    std::string path;                // in full (here or on another machine)
    u32 line = 0, col = 0, len = 0;  // from 0; len: the match's bytes (0: not known)
    std::string text;                // the line as it was found ("": read from the file)
    std::string label;               // said under it (a problem's message, a caller's name)
    u8 severity = 0;                 // a problem's: 1 an error, 2 a warning
    u32 tag = ~0u;                   // (a rename's: which of its file's edits this is)
};

// What the status bar says of the repository (appgit.cpp).
struct GitSummary {
    bool repo = false, merging = false;
    std::string root, branch, head;
    std::string missing;  // (no repository, as git is not installed where the folder is: said)
    int ahead = 0, behind = 0;
    size_t changed = 0;    // files that differ from the last commit, or are new
    size_t untracked = 0;  // (of them, git's untracked: new)
};

class AppCore {
public:
    virtual ~AppCore() = default;

    // The user told: 0 information, 1 a warning, 2 an error (`detail`: more
    // of it, in the messages' log); a note of what is under way taken down
    // once it is done.
    virtual void notify(const std::string& text, int level = 0, const std::string& detail = {}) = 0;
    virtual void unnotify(const std::string& text) = 0;
    // A message with a button, `act` called when it is pressed.
    virtual void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> act) = 0;
    // The user offered to install a tool blit knows (install.hpp's key) on
    // a machine (host "": this one).
    virtual void install_offer(const std::string& key, const std::string& host) = 0;

    // The settings (settings.toml and the folder's own), to be read; this
    // blit's version.
    virtual const Config& config() = 0;
    virtual std::string version() = 0;

    // The folder worked in (the build's, else the file tree's), "" for none;
    // the build's (else the file in front's); the file tree's (null: none
    // is open); the git repository's ("" for none); where a terminal starts
    // with no folder open (the file in front's, else home).
    virtual std::string work_root() = 0;
    virtual std::string build_root() = 0;
    virtual const std::string* open_folder() = 0;
    virtual std::string git_root() = 0;
    // What git last said of the repository worked in; a git command's
    // output (`label`: what the user is told it is doing), for code.
    virtual GitSummary git_summary() = 0;
    virtual void git_ask(std::vector<std::string> args, const std::string& label, std::function<void(bool ok, std::string text)> then) = 0;
    virtual std::string default_workdir() = 0;
    // The folders added beside the file tree's in the session, and those set
    // (the file tree shown with them).
    virtual std::vector<std::string> extra_folders() = 0;
    virtual void set_extra_folders(const std::vector<std::string>& paths, bool show) = 0;
    // Whether blit has a window (false: a test run's, which starts nothing
    // apart).
    virtual bool windowed() = 0;
    // `then` once the build's targets and configurations are known; the run
    // configuration chosen (null: none).
    virtual void when_built(std::function<void()> then) = 0;
    // Whether the build's targets and configurations of a folder are known.
    virtual bool built_for(const std::string& root) = 0;
    virtual const BuildTask* run_config() = 0;
    // The Run button's run configuration if it has a board, else the first
    // that has one (null: none).
    virtual const BuildTask* board_config() = 0;
    // The folder's build tasks and run configurations, as the Run button
    // lists them.
    virtual std::vector<BuildTask> build_tasks() = 0;
    // The run configuration F5 debugs as a board (through its preset; null:
    // none).
    virtual const BuildTask* debug_board_config() = 0;
    // What Debug and Profile would run (the run configuration's program,
    // its arguments and folder); the program the folder's build made.
    virtual void debug_target(std::string* program, std::string* args, std::string* cwd) = 0;
    virtual std::string build_program() = 0;
    // A program started in the debugger, once, the run configuration left
    // as it is.
    virtual void debug_once(const std::string& program, const std::string& args, const std::string& cwd) = 0;
    // The board being debugged: whether it is stopped, what stopped it (a
    // fault's name, "" for none), its memory read (`then` given the bytes
    // and where they were read from), a line given to its debugger (`then`
    // given whether it took it and what it said), its SVD (null: none).
    virtual bool board_stopped() = 0;
    virtual std::string fault_title() = 0;
    virtual void read_memory(u64 addr, u64 len, std::function<void(std::string, u64)> then) = 0;
    virtual void debugger_line(const std::string& line, std::function<void(bool, std::string)> then) = 0;
    virtual const Svd* svd() = 0;
    // The lines the last run with coverage ran in a file (null: none).
    virtual const FileCoverage* coverage_of(const std::string& path) = 0;

    // The file in front: its full path ("" for none, or a tab that is no
    // file); saved if it has changes (false: it was not, and the user was
    // told).
    virtual std::string front_path() = 0;
    // Its path only if the tab shows the file itself ("" for a page or a
    // version of it, which have titles of their own).
    virtual std::string front_file() = 0;
    // Its tab's number (0 for none); a tab closed by its number, without
    // asking (its file is to be opened again).
    virtual u64 front_id() = 0;
    virtual void close_tab(u64 id) = 0;
    virtual bool front_save() = 0;
    // Its text, and the line the cursor is on ("" for none).
    virtual std::string front_text() = 0;
    virtual std::string front_line() = 0;
    // The cursor's line in it, from 0.
    virtual u64 front_cursor_line() = 0;
    // Whether it has changes not saved; a change made to its text (bytes
    // from `at` to `to` replaced), as typing makes one.
    virtual bool front_modified() = 0;
    // The selection in it (Vim's, in modal editing), else the line the
    // cursor is on, the cursor then moved down a line if `step` (code sent
    // to a console or an instrument a line at a time).
    virtual std::string front_selection(bool step) = 0;
    // The selection's text (*selected true), else the whole text, at most
    // `most` bytes of it; *first_line: the line it starts on (from 0).
    virtual std::string front_chosen(u64 most, u64* first_line, bool* selected) = 0;
    virtual void front_edit(u64 at, u64 to, const std::string& with) = 0;
    // Whether a file is open in a tab; an open file's text, its language
    // and its definitions as its syntax tree has them (false: not open, or
    // no grammar for it).
    virtual bool is_open(const std::string& path) = 0;
    virtual bool syntax_of(const std::string& path, std::string* lang, std::string* text, SyntaxStructure* defs) = 0;
    // A file opened in a tab (must_exist: not made if it is not there;
    // false: it was not, and the user was told); a
    // report blit has just written there (`written`: its text, else every
    // file changed on disk read again), opened to be read, not edited, its
    // Markdown shown rendered.
    virtual bool open_file(const std::string& path, bool must_exist = false) = 0;
    virtual bool open_report(const std::string& path, const std::string* written) = 0;
    // A report on the project's shape (Markdown) written to its state's
    // arch folder as `name`.md and opened so.
    virtual void arch_report(const std::string& name, const std::string& text) = 0;

    // A command run in a terminal tab of the build panel, in `dir`, titled
    // `title`; `ended` given its exit status on the main thread.
    virtual void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int status)> ended = {}) = 0;
    // A run configuration's command run there as the build runs it (its
    // problems read as its tool's).
    virtual void run_task(const std::string& dir, const std::string& cmd, const BuildTask& task) = 0;
    // Code run in the folder's Python console, a line in MATLAB's (shown:
    // echoed there; `ended` given its status), each made the first time.
    virtual void python_send(std::string code) = 0;
    // The Python a folder runs (its environment's, as found before; "": not
    // known, or missing).
    virtual std::string python_for(const std::string& dir) = 0;
    virtual void matlab_command(const std::string& line, bool shown, std::function<void(int status)> ended) = 0;
    // A question of blit's MATLAB helper (matlab.hpp), its JSON answer or
    // why there is none given to `done`.
    virtual void matlab_question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string& json, const std::string& why)> done) = 0;
    // A folder opened to work in (true: its session came back); a port
    // forwarded from a machine (as typed in "Forward a port").
    virtual bool open_project(const std::string& dir) = 0;
    virtual void forward_port(const std::string& host, const std::string& typed) = 0;
    // Every language server stopped and started again for the open files
    // (a configuration they read has changed).
    virtual void restart_servers() = 0;
    // A program run on a machine (host "": this one), what it said given to
    // `done` on the main thread.
    virtual void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) = 0;

    // A page of Markdown in a tab (url: where it is from, for its links);
    // a dump's waves; a picture; one of `items` chosen by the user (-1:
    // none).
    virtual void open_page(const std::string& title, std::string markdown, const std::string& url = {}) = 0;
    virtual void open_waves(const std::string& path) = 0;
    virtual void open_trace(const std::string& path) = 0;
    // A dump that is being written shown in the Waves tab (front: brought
    // to the front; again: read anew if it is open), and read again as it
    // grows.
    virtual void show_waves(const std::string& path, bool front, bool again) = 0;
    virtual void waves_changed(const std::string& path) = 0;
    virtual void open_picture(const std::string& path) = 0;
    // A view of a feature's own in a tab: read-only text coloured in runs,
    // opened under `title` (or brought to the front), its number kept in
    // *id; given its text (from off[i] on, style[i]: 3 the accent, 4
    // quieter), the cursor on `line` (-1: where it was) at byte `col` of it
    // (false: the tab is closed).
    virtual void view_open(u64* id, const char* title) = 0;
    virtual bool view_fill(u64 id, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col) = 0;
    // Whether a tab is open, whether it is the one in front; its text.
    virtual bool tab_open(u64 id) = 0;
    virtual bool tab_in_front(u64 id) = 0;
    // The line its cursor is on (-1: it is not open), and that line's text.
    virtual i64 tab_cursor_line(u64 id) = 0;
    virtual std::string tab_cursor_text(u64 id) = 0;
    // Style 5 in a view's text drawn as a fault is (the problems' red).
    virtual void view_faults(u64 id) = 0;
    virtual std::string tab_text(u64 id) = 0;
    // Whether a key pressed in a view is the view's to take (not while Vim
    // inserts or selects); the text the key would type dropped, as the view
    // took it.
    virtual bool view_keys() = 0;
    virtual void key_taken() = 0;
    // A file opened with the cursor at a line and a byte in it (from 0),
    // there once it has loaded; a file at a line and column (from 1; 0:
    // none) in a split with text, a path printed elsewhere mapped to one
    // here (false: none).
    virtual void open_at(const std::string& path, u64 line, u64 col) = 0;
    virtual bool go_to(const std::string& path, u32 line, u32 col) = 0;
    // A table tab named `name` of rows from elsewhere (made by `make` on a
    // worker); `enter` given a row's first cell when Enter is pressed on it.
    using TableMaker = std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)>;
    virtual void open_table(const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) = 0;
    // The tab in front named `title` (a file opened for what it shows).
    virtual void retitle_front(const std::string& title) = 0;
    virtual void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen) = 0;
    // The list just opened by choose(): Enter where no item matches what
    // is typed gives the typed text to `typed`.
    virtual void choose_typed(std::function<void(const std::string&)> typed) = 0;
    // A line typed by the user, a file or a folder picked, in the box at
    // the top, starting from `typed` (nothing called if it is closed).
    virtual void ask(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answered) = 0;
    virtual void ask_file(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) = 0;
    virtual void ask_folder(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) = 0;

    // A set of problems in the Problems list under `title`, in place of the
    // set's last ones (*set 0: a set made, its number kept there).
    virtual void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) = 0;
    // A set of problems taken out of the Problems list.
    virtual void forget_problems(u64 set) = 0;
    // Problems blit found itself, a group of their own named `name`, of a
    // kind (`kind`: the tool's, for where they came from).
    virtual void own_problems(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) = 0;
    // Hits listed in the quickfix list under `title`, and its tab shown.
    virtual void quickfix(std::string title, std::vector<ResultHit> hits) = 0;
    // Expressions added to the debugger's live watch.
    virtual void watch_live(const std::vector<std::string>& exprs) = 0;

    // `work` run on a worker thread (stop: blit is closing), what it gives
    // back then run on the main thread.
    virtual void job(std::function<std::function<void()>(std::stop_token)> work) = 0;
    // The window drawn again: what a feature shows has changed.
    virtual void redraw() = 0;
    virtual MainQueue& main_queue() = 0;
};

}  // namespace blit

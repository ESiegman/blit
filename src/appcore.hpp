#pragma once
// AppCore: the narrow part of the App a feature talks to. A feature that
// is its own class (appulp.hpp, appspice.hpp, appwokwi.hpp,
// appmutation.hpp, appkicad.hpp...) owns its state and its methods and
// reaches the rest of blit only through this: what the user is told, the
// folders worked in, the file in front, running a command, opening a page,
// a tab or a choice, the build's problems and the main thread's queue. It
// does not include app.hpp, so a change to App rebuilds none of them, and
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

class AppCore {
public:
    virtual ~AppCore() = default;

    // The user told: 0 information, 1 a warning, 2 an error; a note of what
    // is under way taken down once it is done.
    virtual void notify(const std::string& text, int level = 0) = 0;
    virtual void unnotify(const std::string& text) = 0;

    // The folder worked in (the build's, else the file tree's), "" for none;
    // the build's (else the file in front's); the file tree's (null: none
    // is open); the git repository's ("" for none); where a terminal starts
    // with no folder open (the file in front's, else home).
    virtual std::string work_root() = 0;
    virtual std::string build_root() = 0;
    virtual const std::string* open_folder() = 0;
    virtual std::string git_root() = 0;
    virtual std::string default_workdir() = 0;
    // `then` once the build's targets and configurations are known; the run
    // configuration chosen (null: none).
    virtual void when_built(std::function<void()> then) = 0;
    virtual const BuildTask* run_config() = 0;
    // The Run button's run configuration if it has a board, else the first
    // that has one (null: none).
    virtual const BuildTask* board_config() = 0;

    // The file in front: its full path ("" for none, or a tab that is no
    // file); saved if it has changes (false: it was not, and the user was
    // told).
    virtual std::string front_path() = 0;
    virtual bool front_save() = 0;
    // Its text, and the line the cursor is on ("" for none).
    virtual std::string front_text() = 0;
    virtual std::string front_line() = 0;
    // The cursor's line in it, from 0.
    virtual u64 front_cursor_line() = 0;
    // A file opened in a tab (false: it was not, and the user was told); a
    // report blit has just written there, opened to be read, not edited,
    // its Markdown shown rendered.
    virtual bool open_file(const std::string& path) = 0;
    virtual void open_report(const std::string& path) = 0;

    // A command run in a terminal tab of the build panel, in `dir`, titled
    // `title`; `ended` given its exit status on the main thread.
    virtual void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int status)> ended = {}) = 0;
    // Code run in the folder's Python console, a line in MATLAB's (shown:
    // echoed there; `ended` given its status), each made the first time.
    virtual void python_send(std::string code) = 0;
    virtual void matlab_command(const std::string& line, bool shown, std::function<void(int status)> ended) = 0;
    // Every language server stopped and started again for the open files
    // (a configuration they read has changed).
    virtual void restart_servers() = 0;
    // A program run on a machine (host "": this one), what it said given to
    // `done` on the main thread.
    virtual void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) = 0;

    // A page of Markdown in a tab; a dump's waves; a picture; one of
    // `items` chosen by the user (-1: none).
    virtual void open_page(const std::string& title, std::string markdown) = 0;
    virtual void open_waves(const std::string& path) = 0;
    virtual void open_trace(const std::string& path) = 0;
    virtual void open_picture(const std::string& path) = 0;
    // A table tab named `name` of rows from elsewhere (made by `make` on a
    // worker); `enter` given a row's first cell when Enter is pressed on it.
    using TableMaker = std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)>;
    virtual void open_table(const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) = 0;
    // The tab in front named `title` (a file opened for what it shows).
    virtual void retitle_front(const std::string& title) = 0;
    virtual void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen) = 0;
    // A line typed by the user, a file or a folder picked, in the box at
    // the top, starting from `typed` (nothing called if it is closed).
    virtual void ask(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answered) = 0;
    virtual void ask_file(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) = 0;
    virtual void ask_folder(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) = 0;

    // A set of problems in the Problems list under `title`, in place of the
    // set's last ones (*set 0: a set made, its number kept there).
    virtual void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) = 0;
    // Hits listed in the quickfix list under `title`, and its tab shown.
    virtual void quickfix(std::string title, std::vector<ResultHit> hits) = 0;
    // Expressions added to the debugger's live watch.
    virtual void watch_live(const std::vector<std::string>& exprs) = 0;

    // `work` run on a worker thread (stop: blit is closing), what it gives
    // back then run on the main thread.
    virtual void job(std::function<std::function<void()>(std::stop_token)> work) = 0;
    virtual MainQueue& main_queue() = 0;
};

}  // namespace blit

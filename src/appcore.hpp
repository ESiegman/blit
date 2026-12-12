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
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

class MainQueue;
struct BuildTask;
struct BuildProblem;

class AppCore {
public:
    virtual ~AppCore() = default;

    // The user told: 0 information, 1 a warning, 2 an error; a note of what
    // is under way taken down once it is done.
    virtual void notify(const std::string& text, int level = 0) = 0;
    virtual void unnotify(const std::string& text) = 0;

    // The folder worked in (the file tree's), "" for none; the build's.
    virtual std::string work_root() = 0;
    virtual std::string build_root() = 0;
    // `then` once the build's targets and configurations are known; the run
    // configuration chosen (null: none).
    virtual void when_built(std::function<void()> then) = 0;
    virtual const BuildTask* run_config() = 0;

    // The file in front: its full path ("" for none, or a tab that is no
    // file); saved if it has changes (false: it was not, and the user was
    // told).
    virtual std::string front_path() = 0;
    virtual bool front_save() = 0;

    // A command run in a terminal tab of the build panel, in `dir`, titled
    // `title`; `ended` given its exit status on the main thread.
    virtual void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int status)> ended = {}) = 0;
    // A program run on a machine (host "": this one), what it said given to
    // `done` on the main thread.
    virtual void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) = 0;

    // A page of Markdown in a tab; a dump's waves; a picture; one of
    // `items` chosen by the user (-1: none).
    virtual void open_page(const std::string& title, std::string markdown) = 0;
    virtual void open_waves(const std::string& path) = 0;
    virtual void open_picture(const std::string& path) = 0;
    virtual void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen) = 0;

    // A set of problems in the Problems list under `title`, in place of the
    // set's last ones (*set 0: a set made, its number kept there).
    virtual void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) = 0;
    // Expressions added to the debugger's live watch.
    virtual void watch_live(const std::vector<std::string>& exprs) = 0;

    virtual MainQueue& main_queue() = 0;
};

}  // namespace blit

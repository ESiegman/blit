#pragma once
// BuildAccess: the build as a feature sees it. Its targets and run
// configurations once they are known (the one chosen, the board's, the
// one F5 debugs), what it would run and made, a run configuration's
// command run, its problems, and its being looked at again.
// One of the narrow interfaces AppCore is made of (appcore.hpp): a
// feature that needs no more than these takes them, not the whole of
// AppCore. App lends it (App::Lent, appcore.cpp); calls are from the
// main thread.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct BuildTask;
struct BuildProblem;
struct RunEnvironment;
struct SyncRules;

// A target the project runs on (the Targets tool window's card, the
// toolbar's chooser): 0 this machine, 1 an STM32, 2 an ESP32, 3 an FPGA,
// 4 a GPU, 5 another machine.
struct TargetChoice {
    u8 kind;
    std::string name, detail;
};

// A machine, as its tabs and the toolbar show it: its name in words, and
// its colour (remote.host_colors) where it has one.
struct MachineShown {
    std::string host;  // ssh's name for it ("" this one)
    std::string name;  // "My Mac", "box", "box (offline)"
    bool tinted = false;
    float rgb[4] = {0, 0, 0, 1};
};

// Where what the Run button runs takes place (the toolbar's action), as it
// is now: the file in front does not change it.
struct RunPlace {
    std::string verb, what;   // what Run does, and to what: "Build" "app" (both empty: nothing chosen)
    MachineShown on;          // the machine it is done on
    bool up = true;           // that machine can be run on now
    std::string board;        // what the Flash button does: "Program Basys 3" ("" no board chosen)
    MachineShown board_on;    // and where that is done
    std::string held;         // why Run would start nothing ("" it would)
    std::string file, whose;  // the file in front, and the target or machine it belongs to, where that is another ("" it is not)
    MachineShown last, debug;  // the machines the last run ran on, and the debugger's program is on (this one's has no name here)
};
// What may be done while the folder's tasks are still being read, or its
// machine is being connected to: nothing; wait for them, with what is
// asked for shown as waiting (a flash); be started without them (F5).
enum class RunWait : u8 { kNone, kWaits, kStarts };

class BuildAccess {
public:
    virtual ~BuildAccess() = default;

    // `then` once the build's targets and configurations are known; the run
    // configuration chosen (null: none).
    virtual void when_built(std::function<void()> then) = 0;
    // Whether the build's targets and configurations of a folder are known.
    virtual bool built_for(const std::string& root) = 0;
    virtual const BuildTask* run_config() = 0;
    // The Run button's run configuration if it has a board, else the first
    // that has one (null: none).
    virtual const BuildTask* board_config() = 0;
    // Which files the project's builds send back here, for one on another
    // machine (its .blit/sync.toml: artifactsync.hpp); and the folder on the
    // machine its boards are plugged into: the project's own, or the one here
    // those files go into (flash = "here"), where the flash tool then runs.
    virtual const SyncRules& sync_rules() = 0;
    virtual std::string boards_root() = 0;
    // The folder's build tasks and run configurations, as the Run button
    // lists them.
    virtual std::vector<BuildTask> build_tasks() = 0;
    virtual const std::string& lacks(const BuildTask& t) = 0;  // what it needs is not there: its words, blit's offer to install it with them
    // The run configuration F5 debugs as a board (through its preset; null:
    // none).
    virtual const BuildTask* debug_board_config() = 0;
    // What Debug and Profile would run (the run configuration's program,
    // its arguments and folder); the program the folder's build made.
    virtual void debug_target(std::string* program, std::string* args, std::string* cwd) = 0;
    virtual std::string build_program() = 0;
    virtual std::string build_program_seen() = 0;  // (for what is drawn each frame: the last answer, looked for again on a worker)

    // A run configuration's command run there as the build runs it (its
    // problems read as its tool's).
    virtual void run_task(const std::string& dir, const std::string& cmd, const BuildTask& task) = 0;

    // The build's problems, as the Problems list has them.
    virtual const std::vector<BuildProblem>& build_problems() = 0;

    // The folder's build looked at again (what it builds has changed);
    // whether a run configuration of another tool's may run in a folder (only
    // a trusted one); the build environment chosen (null: none); the process
    // the Run button's configuration runs in (0: none here).
    virtual void build_changed() = 0;
    virtual bool trusted_for(const std::string& root, const BuildTask& t) = 0;
    // Whether what a file of the folder's own .blit says (`name`, in
    // sim.json, cosim.json or hostlogic.json) may run: in a folder held back
    // (trust.hpp), asked, `what` it runs shown.
    // (whose: "this project's own code"; "": from the folder's .blit)
    virtual bool trusted_to_run(const std::string& root, const std::string& name, const std::string& what, const std::string& whose = {}) = 0;
    // Whether the run configuration chosen may run (none chosen: yes). Asked
    // before anything runs its program, its arguments or its environment:
    // debug_target gives another tool's too.
    virtual bool run_config_trusted() = 0;
    // The run configuration chosen given to Debug and Profile again, where
    // it names the file in front and that is another now.
    virtual void run_config_take() = 0;
    virtual const RunEnvironment* run_environment() = 0;
    virtual i64 run_config_pid() = 0;

    // A set of problems taken out of the Problems list.
    virtual void forget_problems(u64 set) = 0;

    // A tab's own problems (`doc`: its number, their set's) in the Problems
    // list under `title`, in place of its last ones.
    virtual void build_crashes(u64 doc, const std::string& title, std::vector<BuildProblem> found) = 0;

    // Whether a run of any of the build's tasks is still going.
    virtual bool build_live() = 0;

    // `go` once the build has made `what` (built first if it is not current).
    virtual void build_first(const std::string& what, std::function<void()> go, const BuildTask* config = nullptr, std::function<void(const std::string& why)> no = {}) = 0;

    // Every program the build makes that is there.
    virtual std::vector<std::string> build_programs() = 0;

    // The run configuration of that name chosen (false: none).
    virtual bool run_config_choose(const std::string& name) = 0;

    // The Build tab drawn again (what it lists has changed).
    virtual void build_tab_changed() = 0;

    // The Run button's task's name; a build's results said beside its
    // terminal tab's title (`doc`: the tab).
    virtual std::string build_chosen() = 0;
    virtual void build_results(u64 doc, const std::string& words) = 0;

    // The build's problem picked in the Problems tab while it has the keyboard
    // (-1: none).
    virtual i64 problem_picked() = 0;

    // The tab the build's problem `i` was read from (its number; 0: none).
    virtual u64 build_problem_doc(size_t i) = 0;

    // For the tests (apptest.hpp): the command a run's tab ran; a build task
    // run by its key (false: it is not there); whether the folder has HDL
    // sources (a Targets card's); the build's first run under way, waited for.
    virtual std::string task_command(u64 doc) = 0;
    virtual bool run_task_key(const std::string& key) = 0;
    virtual bool lab_hdl() = 0;
    virtual bool build_first_busy() = 0;
    virtual bool build_wait() = 0;

    // A file's problems read as the build's (a compiler's output, a crash
    // report).
    virtual void build_read(const std::string& path) = 0;

    // The build's problem at the cursor, or picked in the Problems tab (-1:
    // none).
    virtual i64 build_problem_here() = 0;

    // What a run on another machine wrote beside a file there, looked for.
    virtual bool ran_there(const std::string& path) = 0;

    // A build task or run configuration of the Build tab's run by its name
    // (false: none so named).
    virtual bool build_run_named(const std::string& name) = 0;

    // Problems found in a run's terminal tab's output, as the build's.
    virtual void run_problems(u64 doc, std::vector<BuildProblem> found) = 0;

    // A task run as a run of a Build tab's row (`row`: its task_key) in the
    // build's output terminal, its tab's number (0: it could not be run); a
    // word said on a row in place of a run; the last run's output, its lines
    // each after a "|" ("no output": none); the folder's run configurations
    // read now, if something waits for them (the tests).
    virtual u64 build_run_on(const std::string& row, const std::string& dir, const BuildTask& task) = 0;
    virtual void build_note(const std::string& row, const std::string& words) = 0;
    virtual std::string build_last_output() = 0;
    virtual void build_settle_waiting() = 0;

    // A command with the Build tab's ${...} filled in.
    virtual std::string with_build_vars(const std::string& cmd) = 0;

    // A build's problems of one id forgotten.
    virtual void build_forget(u64 id) = 0;

    // The Targets tool window's targets, the one chosen, what a card offers,
    // whether a command is offered for the project, whether its tools are here
    // for a kind of target, a card's command run, the Inspector, the mouse
    // over them; the build's and the language servers' problems counted as the
    // status bar counts them (errors, warnings); what the last run did; the
    // build: a task chosen, run, stopped.
    virtual std::vector<TargetChoice> lab_choices() = 0;
    virtual size_t lab_selected() = 0;
    virtual void lab_select(size_t i) = 0;
    virtual std::vector<std::pair<std::string, std::string>> lab_menu(size_t i) = 0;
    // Where a run takes place; why one may not start now ("" it may: what
    // is chosen to run on is not connected, or is not where the folder is),
    // never done here in its place; and the switch to where the file in
    // front belongs, made only when the user asks for it.
    virtual RunPlace run_place() = 0;
    virtual std::string run_held(const std::string& what, RunWait wait) = 0;
    virtual void run_place_switch() = 0;
    virtual bool lab_allows(std::string_view command) = 0;
    virtual bool lab_ready(int kind) = 0;
    virtual bool lab_run(const std::string& command) = 0;
    virtual void lab_rescan() = 0;
    virtual bool lab_built_ok() = 0;
    virtual std::string lab_failed_note() = 0;
    virtual bool lab_inspector_on() = 0;
    virtual void lab_toggle_inspector() = 0;
    virtual bool lab_hover(int px, int py) = 0;
    virtual bool lab_mouse_down(int px, int py) = 0;
    virtual std::pair<u32, u32> problem_counts() = 0;
    virtual std::string build_activity() = 0;
    virtual void build_choose(const std::string& key) = 0;
    virtual void build_run(int index) = 0;
    virtual void build_stop() = 0;

    // The build waited for, a folder's build ready, then.
    virtual void build_first_settle() = 0;
    virtual bool build_ready_for(const std::string& root) = 0;
    virtual void build_when_ready(std::function<void()> go) = 0;

    // Problems given under a name in the Problems tab.
    virtual void build_given(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) = 0;
};

}  // namespace blit

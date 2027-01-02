#pragma once
// Building (builds.cpp): what the working folder builds with (build.cpp's
// finders, run.json's run configurations, and what init.lua adds), the
// Build tab, the Run button at the window's top right, the runs of tasks
// in output terminals and the problems their output reports (the Problems
// tab's, F8's, and the underlines in the text). This is its state and its
// logic; the app around it (appbuild.cpp) has the splits, the editor and
// the frame, and is the Host: what the build asks of the rest of blit (a
// terminal to run a command in, the board flashed, the tests told, the
// debugger and the profiler given the run configuration, and the rest).
// What its workers find wakes the main loop as Wake::kBuild.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "askanswer.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "common.hpp"
#include "fsio.hpp"
#include "jobrows.hpp"
#include "look.hpp"
#include "ninjaprogress.hpp"

namespace blit {

// A configuration (its JSON object) put in run.json's "configurations":
// appended after the others, or a new file with it alone (appqemu.cpp).
bool run_json_add(const std::string& path, const std::string& config, std::string* why);

// The newest firmware (an ELF for another machine than this one) in the
// folders a project's build writes into (build*, out, Debug, .pio, ...), as a
// full path; "" when none is made, and for a project on another machine.
std::string built_firmware(const std::string& root);

class Editor;
struct FrameDesc;
struct GridSpec;
struct SerialPortId;
struct SyncRules;
struct TermLines;
struct TextBox;

// The build's problems as the Problems tab heads them: a group for each
// open run that has some or failed with none, and one for a file they were
// read from, in their order; each a stretch of Builds::build_problems().
struct BuildGroup {
    std::string title;    // the run's name, or the file's
    std::string state;    // how the run goes: "running…", "done", "stopped", "failed (exit 2)" ("" for a file)
    bool failed = false;  // (that said as a failure)
    std::string why;      // one that failed with no error in its output, under its heading: "no problem found in its output", "cmake is not installed on this Mac"
    u32 first = 0, count = 0;
};

// (BuildCounts: build.hpp, so that App can hold one without this header.)

// A run that has ended, as the Recent Runs feed takes it (Builds::Host::run_over).
struct BuildRunOver {
    u64 doc = 0;
    std::string name, kind, cmd, dir, log;  // (log: its output, as its terminal has it)
    int status = 0;
    bool stopped = false;
    u32 errors = 0, warnings = 0;
    double seconds = 0;
    i64 started_at = 0;
    std::string line = {};  // the whole line its terminal ran, where `cmd` is not it (no task's, one in a clean environment)
};

class Builds {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual void redraw() = 0;
        virtual void frame() = 0;  // (the tests: a frame drawn now)
        virtual bool front() = 0;  // the window is in front
        virtual bool toolbar() = 0;  // the frame's toolbar shows the chosen task (in place of the Run button: appstudio.cpp)
        virtual std::string root() = 0;  // the folder worked in (else the default one)
        // Why nothing may be started for that folder ("" it may): a machine
        // chosen that the folder is not on, or the one asked for that could
        // not be reached; and by the connection to the folder's own machine
        // alone (down_only: not while it is still being made).
        virtual std::string run_elsewhere(const std::string&) { return {}; }
        virtual std::string machine_refuses(const std::string&, const std::string&, bool) { return {}; }
        virtual bool several_folders() { return false; }  // folders are added beside the first in the session (the Build tab names whose tasks it shows)
        virtual TaskVars vars() = 0;     // what a task's command may name, from the file in front
        virtual bool notify_runs() = 0;      // (build.notify: a run that ends behind another window said by the system)
        virtual void system_say(const std::string& title, const std::string& body, u64 doc) = 0;  // that notification (held while presenting)
        virtual bool inline_problems() = 0;  // (lsp.inline: the cursor line's first error in words after it)
        virtual void notify(const std::string& text, int level = 0) = 0;
        virtual void unnotify_starting(const std::string&) {}  // (the messages on show that start so, taken down)
        // Whether a task that writes to hardware may run now: false when a
        // script asked and hardware is not armed for scripts (said so).
        virtual bool hardware_armed(const std::string& what) = 0;
        virtual bool confirm(const std::string& question, const std::string& yes) = 0;
        virtual void choose_item(const std::string& title, std::vector<std::string> items, std::function<void(int)> chose) = 0;
        virtual void ask_text(const std::string&, const std::string&, AskTake) {}  // (a line typed, from what is there now)
        virtual void open_path(const std::string& path) = 0;
        virtual bool go_to_place(const std::string& path, u32 line, u32 col) = 0;
        virtual Editor* editor_of(u64 doc) = 0;  // an open document's text (null: it has gone)
        // The side panel.
        virtual int panel_px() = 0;
        virtual int panel_tab() = 0;
        virtual void panel_toggle() = 0;
        virtual void panel_show_build() = 0;
        virtual void panel_show_problems() = 0;
        virtual void panel_problem_seen(size_t i) = 0;
        // A command run in an output terminal (in the terminals' split, by
        // the last run's `near`, `old`'s tab closed): its tab's document (0:
        // it could not start). And a terminal's program ended, its process,
        // its lines, what they have to say taken in.
        virtual u64 open_run(u64 near, u64 old, const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems, const BuildTask* task) = 0;
        virtual bool close_tab(u64 doc) = 0;  // (and its program; false: it is in no split on show)
        virtual void term_stop(u64 doc, bool hard) = 0;
        virtual i64 term_pid(u64 doc) = 0;
        virtual bool term_lines(u64 doc, TermLines* out) = 0;
        virtual void term_sync() = 0;
        // init.lua's systems and handlers.
        virtual void script_build(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* tasks) = 0;
        virtual std::vector<std::string> script_hidden_builds() = 0;
        virtual void script_build_event(bool done, const std::string& name, const std::string& kind, const std::string& command, int status, u32 errors, u32 warnings, bool stopped, double seconds) = 0;
        // What puts optimisation remarks read from files in order, by the profile on show (run on the worker that read them).
        virtual std::function<void(std::vector<BuildProblem>*)> remarks_order() { return {}; }
        // The others a run concerns.
        virtual void config_taken(const BuildTask& t, const std::string& cwd) = 0;  // the run configuration Debug and Profile take
        // The words that run the Python of a folder's project; false: not known
        // yet, `then` (if any) is run once it is.
        virtual bool python_for(const std::string&, std::string*, std::function<void()>) { return true; }
        virtual void folder_left(const std::string& was, const std::string& now) = 0;  // another folder's tasks read: what Debug and Profile ran in the last folder (and not in this one) forgotten
        // A task from another tool's files (BuildTask::foreign) run in `root`:
        // true where the folder is trusted, or is now (asked, its command shown).
        virtual bool trusted_for(const std::string& root, const BuildTask& t) = 0;
        virtual void flash_task(const BuildTask& t) = 0;
        virtual void flash_ended(u64 doc, bool ok, const std::string& kind) = 0;
        virtual void firmware_monitor(const BuildTask& t) = 0;
        // A finder's task that uses its board through a tool of its own: the
        // board borrowed for it (devicedesk.hpp), `go` run once it is had, with
        // the serial port it is on ("": not known) (not
        // at all when it cannot be, which is said); the run it is for (0: it
        // could not start); that run ended (well: with 0, not stopped).
        virtual void board_borrow(const BuildTask& t, std::function<void(const std::string& port)> go) = 0;
        virtual void board_run(u64 doc) = 0;
        virtual void board_run_ended(u64 doc, bool well) = 0;
        virtual void run_failed(u64) {}  // (the Run button's run failed, not stopped: its output to its first problem)
        virtual void debug_target(std::string*, std::string*, std::string*) {}  // (the Debug tab's program, arguments and folder)
        virtual void run_crashed(const std::string&, const std::string&, const std::string&, i64) {}  // (a run ended by a crash signal: its core or crash report offered)
        virtual void sim_ended(u64 doc, const std::string& dir, const std::string& cmd, i64 started_at) = 0;
        // (An FPGA build's: what it came to read from the reports it wrote and its output, appfpgaresults.cpp.)
        // And as a task's run begins, if it is one: its sources as they are now.
        virtual void fpga_began(u64 doc, const std::string& key, const std::string& kind, const std::string& cmd, const std::string& dir, i64 started_at) = 0;
        virtual void fpga_ended(u64 doc, const std::string& key, const std::string& name, const std::string& dir, i64 started_at, u32 errors, u32 warnings) = 0;
        virtual void gpu_run_ended(u64 doc, const std::string& dir, const std::string& cmd, int status, bool stopped, i64 started_at) = 0;  // (a GPU program's: its kernel log, its resource remarks, its rocr-debug-agent dump)
        // A task's run that went well: benchmark results it wrote (to a file
        // its command names, else as its output) kept beside the project.
        virtual void bench_ended(u64 doc, const std::string& dir, const std::string& cmd, const std::string& name, i64 started_at) = 0;
        // Any run that ended, not stopped: kept with what it read and wrote (appprov.cpp).
        virtual void run_ended(const std::string&, const std::string&, const std::string&, int, i64) {}
        // Any run that ended, stopped too: the Recent Runs feed's (appruns.cpp).
        using RunOver = BuildRunOver;
        virtual void run_over(const RunOver&) {}
        virtual void run_closed(u64 doc) = 0;  // a run's terminal closed (or given to another run) with its program still going
        virtual void test_ended(u64 doc) = 0;
        virtual void test_output(const std::string& task, const std::string& key, const std::vector<BuildScan::TestResult>& results) = 0;
        virtual bool ran_there(const std::string& dir) = 0;  // (on another machine: what it wrote looked for there, and git with it)
        virtual void git_look() = 0;
        virtual bool save_file(const std::string&) { return true; }  // (the file a task's command names, vars().file: its changes saved. False: they are not, or not yet)
        virtual bool file_open(const std::string&) { return false; }  // (a file open in a tab: what changes it may be its owner's saves)
        // The user's batch jobs (appslurm.cpp), a row each (jobrows.hpp) in
        // a Jobs section under the tasks; one asked for by its key; and
        // their queues looked at again.
        virtual std::vector<BuildJobRow> jobs() = 0;
        virtual void job_ask(const std::string& key, JobAsk what) = 0;
        virtual void jobs_again() = 0;
    };

    Builds(Host& host, BuildCounts& counts);
    ~Builds();
    Builds(const Builds&) = delete;
    Builds& operator=(const Builds&) = delete;

    // The folder, its tasks and run configurations.
    void build_follow();   // after each frame: the folder looked at, when it changed
    void build_sync();     // what the workers found
    void build_changed();  // look again (init.lua's systems changed, or Cmd+R)
    void build_settle();   // looked at now, and waited for
    std::vector<BuildTask> build_tasks();
    // What the tasks and run configurations there are now set for what they
    // run ("NAME=value"): not to be kept with a run (runfeed.hpp's KeptEnv).
    // (whose: the one a run named `run` has them from: itself, or the
    // configuration chosen, as tests have.)
    std::vector<std::string> env_values(const std::string& run = {}, std::string* whose = nullptr) const;
    bool build_ready_for(const std::string& root);
    bool build_has_matlab() const;  // (the folder's tasks, as last looked at, run MATLAB: not waited for)
    void build_when_ready(std::function<void()> go);
    bool build_waiting() const;
    std::string build_looked_root(const std::string& otherwise) const;  // the folder its tasks are from, once looked at
    const BuildTask* run_config() const;
    void run_config_take();
    void run_config_edit();
    const BuildTask* board_config();
    // The folder's .blit/sync.toml, for one on another machine (artifactsync.hpp),
    // and the folder on the machine its boards are plugged into: itself, or
    // the one here its files are fetched into (flash = "here").
    const SyncRules& sync_rules() const;
    std::string boards_root() const;
    const BuildTask* board_config_on(const SerialPortId& port);
    // The program the folder's build made (its newest, not a test's): what
    // Debug and Profile run when no run configuration or choice says.
    std::string build_program();
    std::string build_program_seen();  // (for what is drawn: the last answer, looked for again on a worker)
    std::string build_chosen() const;
    bool build_chosen_auto() const;  // (blit chose it, as the default: a session does not keep it)
    void build_choose(const std::string& key);
    bool run_config_choose(const std::string& name);  // (the run configuration of that name chosen: false, none)
    void build_environment_apply();
    const RunEnvironment* run_environment() const;
    i64 run_config_pid();
    void build_option(int row);
    void build_of_file();  // (the target the file in front is built into, built)

    // Runs.
    u64 build_command(const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems = {}, const BuildTask* task = nullptr);
    u64 build_run_on(const std::string& row, const std::string& dir, const BuildTask& task);
    void build_note(const std::string& row, const std::string& words);
    void build_run(int index, const std::string& chosen = {});
    void build_run_task(BuildTask t, const std::string& chosen);
    bool python_put(BuildTask* t, std::function<void()> then);
    void build_run_now(const BuildTask& t, const std::string& key, const std::string& cmd, bool on_board, bool at_root = false);  // (at_root: from the folder itself, the command goes to the task's own)
    void build_default();  // the folder's build (its default Build task), whatever the Run button runs
    bool build_run_named(const std::string& name, bool choose = false);  // (choose: made the Run button's too, as Space then Enter)
    bool run_with_args(const std::string& args);
    std::string run_command(u64 doc) const;  // the command a run's tab ran ("": none known)  // the Run button's run configuration run once with these arguments in place of its own (false: none chosen)
    void build_stop();
    // A task that is still running, chosen (the only one: at once), stopped;
    // and the run of a tab ended, asked first when it has run a while.
    void build_stop_pick();
    void build_stop_run(u64 doc);
    // A task chosen, and the files it is run again for as they change
    // (taskwatch.hpp); one no longer run so.
    void build_watch_pick();
    void build_watch_end_pick();
    bool build_watch(const std::string& key, const std::string& globs);  // (false: no such task, or no glob)
    // The folder's build, or a task chosen, run in a clean environment: in a
    // copy of the folder without what it ignores, with none of what only the
    // shell's own files set (cleanenv.hpp).
    void build_clean();
    void build_clean_pick();
    bool run_clean_again(const std::string& name);  // the run "Build (clean)" once more (false: no task is called Build now)
    bool build_stop_named(const std::string& name);  // the run under way, if it is that task's: stopped, without asking
    bool build_left(u64 doc) const;
    void build_ended(u64 doc, int status, const std::string& missing);
    // What a task needs is not there: noted, for the offer to install it
    // (missing.hpp) that its message then has. Its words.
    const std::string& lacks(const BuildTask& t);
    void build_forget(u64 doc);
    void run_kept(u64 doc, double took);
    bool program_take();
    void build_first(const std::string& what, std::function<void()> go, const BuildTask* config = nullptr, std::function<void(const std::string& why)> no = {});
    bool build_first_busy() const;
    void build_first_take();
    int build_wait_ms() const;
    void build_older(int seconds);
    bool build_idle() const;  // (the run ended, and the targets' list and a file's problems are in)

    // What runs report.
    void build_found(u64 doc, std::vector<BuildProblem> found);
    void build_hidden(u64 doc, u32 more);  // (problems of the run the project's rules hide: counted on its heading)
    void build_crashes(u64 doc, const std::string& title, std::vector<BuildProblem> found);
    void build_outcome(u64 doc, std::vector<BuildScan::TestResult> results, const BuildScan::Outcome* outcome);
    // What an FPGA build came to, read once it has ended (its timing and
    // use, set against its run before), in words for its row: in the place
    // of what its output alone said.
    void build_results(u64 doc, const std::string& words);
    void build_progress(u64 doc, const BuildScan::Progress& p);
    void build_steps(u64 doc, const BuildSteps& steps);  // (how far the run has got by its own count: Ninja's [n/m])
    std::string build_run_words(u64 doc) const;            // (how far a run has got, for the list of running jobs: "412/1290"; "" where it does not say)
    const std::vector<BuildProblem>& build_problems() const;
    u64 build_problem_doc(size_t i) const;  // the tab of the run that said problem i (0: a file's read, a serial tab's, or none)
    const std::vector<BuildGroup>& build_groups();
    int build_failed() const;
    std::string build_failure() const;
    void build_read(const std::string& path);  // (a full path)
    // Problems found by blit itself (the porting lint's), as a file read is:
    // a group of their own, named `name`, in place of a file read before.
    void build_given(const std::string& name, const std::string& kind, std::vector<BuildProblem> found);
    void build_go(size_t i);
    bool build_step(int by, const std::function<bool(size_t)>& shown = {});  // F8: the next problem, of those `shown` (none: all); false if there is none
    // Its problems underlined in the text of the document in front (`doc`,
    // its editor `ed`, its full path `full`; none: no file's), in `grid`, its view's edge at
    // column `edge`, the cursor on line `cur_line`.
    void build_marks(u64 doc, Editor* ed, const std::string& full, GridSpec* grid, u32 edge, u64 cur_line);
    std::string build_marks_dump(u64 doc);

    // The Build tab, and the Run button at the top right of a window
    // `window_w` wide whose tab bar is `bar` pixels tall (none on the
    // start screen).
    void build_panel_draw(TextBox& box, bool focused);
    void build_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool build_panel_key(const SDL_KeyboardEvent& k);
    std::string build_label(int window_w) const;
    // The toolbar's activity field: the task that ran last, as it ended ("Run app · Done in 1.3 s"), or what runs now.
    std::string build_activity(int window_w) const;
    void build_measure(int window_w, int bar, bool start_shown);
    int build_reserve() const;
    void build_layout(int w, int bar, FrameDesc& fd);
    bool build_mouse_down(const SDL_MouseButtonEvent& b, int px, int py);

    // (The tests.)
    std::string build_dump(const std::string& what = {});
    bool build_watch_ran(u32 times) const;  // (the tests: rerunwait)
    std::string build_progress_dump(int window_w);
    std::string build_wait_left() const;
    bool build_busy() const;
    bool build_live() const;  // (a run of any task still going)
    // Why `what` may not start now ("" it may), so that it is never done by
    // the tasks of another folder, or here in place of a machine that is not
    // connected: its folder's tasks are not read yet (waits: that is no
    // reason, they are waited for, or done without), its machine is down.
    // starts: what is started without the folder's tasks is not to take the
    // last folder's for them.
    std::string run_refused(const std::string& what, bool waits = false, bool starts = false);
    // The task the Run button runs, of the folder worked in (null: none, or
    // not read yet; known: what was last read of it, while it is read again).
    const BuildTask* build_current(bool known = false) const;
    std::string build_ran_in() const;  // the folder the last run ran in ("" none has)
    u64 build_overs() const;  // (how often a run ended and left none going: one that began and ended between two looks at build_live is counted)

private:
    struct State;
    Host& host_;
    BuildCounts& c_;
    std::shared_ptr<State> s_;  // (its workers hold it weakly)

    int default_task();  // (build_default's: -1, none)
    void build_first_now(const std::string& what, std::function<void()> go, const BuildTask* config, std::function<void(const std::string& why)> no);
    std::string clean_task(const BuildTask& t);
    void run_clean(int index, const std::string& chosen);
    // What is asked before a task runs (one of its choices, its parameters):
    // `go` given the command. False: nothing to ask.
    bool ask_first(const BuildTask& t, std::function<void(const std::string& cmd)> go);
    std::string file_command(const BuildTask& t) const;  // (a file of no project's: loosefile.hpp)
    std::string with_choices(const BuildTask& t, const std::string& cmd, const std::string* type = nullptr, const std::string* target = nullptr) const;
    void build_of_file_take();
    std::string task_command(const BuildTask& t);  // (CMake's and Meson's build type and target in it)
    bool may_run(const BuildTask& t, const std::string& chosen = {});  // (what it needs is there, its folder trusted, hardware armed: else said)
    // The services a task needs started and waited for, then `go` with the
    // line that runs the rest of what it needs, to stand before its command.
    using PlanFn = std::function<void(const std::string& first)>;
    bool needs_first(const BuildTask& t, const std::string& what, const std::string& clean, PlanFn go, std::function<void(const std::string&)> no = {});
    void chain_step();
    void chain_off(const std::string& why, int level = 0);
    void service_look();
    void watch_look();
    void clean_ended(u64 doc, int status);
};

}  // namespace blit

#pragma once
// "Record a profile", the Profile tab, profiles opened and compared, and
// traces (appprofile.cpp, apptrace.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "pythonaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

namespace blit {

struct ProfileFunc;  // (profile.hpp)

// What the Profile tab runs, for a measurement (another feature's too: appcounters.cpp).
struct MeasureRun {
    std::string program, there;    // as the tab has it; its path on its machine
    std::string host, name, args;  // (host "": this machine; args: a shell's words, " < file" after them where it is given an input file)
    bool reads = false;            // (it is: a tool that runs it several times has to be given a shell that opens it each time)
    std::string dir;               // where it runs, for fs_run
    std::vector<std::string> env;  // "NAME=value"
    std::string command() const;   // the shell's words that start it, its environment set
};

// A measurement as Recent runs keeps it (finishedruns.hpp).
struct MeasureKept {
    std::string maker, name;  // who runs it again (RunMaker's name); what was measured: "perf stat"
    std::string more = {};    // what that is told besides the program, as JSON (",\"group\":\"MEM\"")
    // What was found, written by the work on its worker.
    std::string summary = {}, log = {};  // in a few words ("": "ok"); what there is to read of it
    std::string file = {}, text = {};    // what it made, and the name that goes by ("": nothing)
    bool failed = false;
    void no(const std::string& why) { failed = true, summary = "not measured", log = why + "\n"; }
};

class ProfileFeature {
public:
    ProfileFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                   DebugAccess& debug, PythonAccess& python, PerfAccess& perf, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                   SessionAccess& session, ViewAccess& views, WriteAccess& writes)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), python_(python),
          perf_(perf), frame_(frame), layout_(layout), input_(input), session_(session), views_(views), writes_(writes) { runs_listed(); }
    void prof_take(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env, const std::string& matlab = {}, bool chosen = true, const std::string& config = {});  // (config: the run configuration's name)
    void folder_left(const std::string& was, const std::string& now);  // what Debug and Profile ran in the last folder forgotten (appbuild.cpp)
    std::string prof_target() const;
    void prof_start();
    void prof_record(bool built = false);  // (built: the folder's build first has been done)
    void prof_stop();
    void prof_sync();
    void prof_gpu_check();  // (whether the program has the GPU's code in it, asked again when it changes)
    bool prof_gpu_known() const;     // (that, for the tests: known now)
    void prof_kind_default();         // the kind to record, as whether it has the GPU's code says
    std::string prof_kind_word() const;  // (what the next recording is of, for the tests: "time", "gputrace", ...)
    void prof_take_profile(std::shared_ptr<struct Profile> p);
    void prof_open_pick();  // "Open a profile…"
    void prof_attach_pick();  // "Attach the profiler to a running program…"
    void prof_attach(i64 pid, const std::string& name);
    void prof_python(const std::string& kind);  // a Python program's lines timed ("lines"), its calls traced ("calls"), the objects it keeps ("objects")
    void prof_stat();  // "Count the Profile tab's program's events (perf stat)"
    // What the Profile tab runs; false, and said, where nothing is chosen.
    bool measure_run(MeasureRun* r);
    // `work` done on a worker as the tab's measurement, which its Stop ends
    // (the token given); `doing` said while it is. What it gives back runs
    // on the main thread, unless it was stopped ("Stopped " + `what`).
    // `kept`: what Recent runs says of it, filled in by the work.
    void measure(const std::string& doing, const std::string& what, const MeasureRun& run, const std::shared_ptr<MeasureKept>& kept, std::function<std::function<void()>(std::stop_token)> work);
    // The Profile tab set to the program of a run kept (a recording's or a
    // measurement's), to run it again; false, and said, where it cannot be.
    bool target_again(const struct FeedRun& r);
    void prof_energy();  // "Measure the Profile tab's program's energy (RAPL)"
    void prof_insns();  // "Show the profiled function's instructions by cost" (I)
    void prof_compare_pick();
    void prof_export();  // "Export the profile…"
    void prof_mouse_up();
    void prof_set_stretch(double t0, double t1);
    bool prof_pick(const std::string& section, u32 n);
    void prof_panel_draw(struct TextBox& box, bool focused);
    void prof_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool prof_panel_key(const SDL_KeyboardEvent& k);
    void prof_layout(FrameDesc& fd);
    void prof_marks(FrameDesc& fd);
    bool prof_mouse_down(const SDL_MouseButtonEvent& b);
    bool prof_mouse_motion(const SDL_MouseMotionEvent& m);
    bool prof_wheel(const SDL_MouseWheelEvent& w);
    bool prof_key(const SDL_KeyboardEvent& k);
    void prof_set(const std::string& what, const std::string& value);
    bool prof_busy() const;
    std::string prof_dump();
    std::string prof_note(bool sum = false);  // (the profile in front's note: what its heading warns of)
    std::string prof_levels();  // (its flame graph's levels in view, of how many)
    void cpu_topology();  // "Show the CPU topology"
    void prof_openmp();   // "Show the profile's OpenMP regions"
    void prof_topdown();  // "Show where the Profile tab's program's pipeline slots go (top-down)"
    const struct Profile* prof_build_times() const;  // (a build's times open in a tab, if one is: kind "build")
    void prof_show_func(u32 func);  // the profile whose times are in the code, in its tab, with that function chosen
    const struct Profile* prof_shown() const;  // (appprofile.cpp: the profile whose times are in the code, if any)
    void trace_pick();
    void trace_open(const std::string& path);
    void trace_memory();
    void trace_copies();  // "Show the trace's copies that could overlap with work"
    u64 copies_doc_ = 0;  // (its page)
    PerfAccess::TraceSeen trace_seen(u64 tab);
    void trace_cursor_to(u64 tab, double ns);
    // "Show the trace's calls between modules…" (tracecalls.hpp): of the
    // range chosen in the trace in front, or the window it shows, the
    // modules asked for, then a diagram tab. And an arrow of it followed:
    // that span chosen in the trace's tab (false: it is closed).
    void trace_calls_pick();
    bool trace_span_go(u64 tab, u32 span);
    bool trace_time_go(u64 tab, u64 ns);
    std::string trace_file(u64 tab);
    void trace_waits();  // "Show where the GPU's waves waited"
    void trace_traffic();  // "Show what the trace's GPUs sent each other": of the range chosen in it, else of all of it
    bool trace_loading() const;
    void trace_layout(FrameDesc& fd);
    bool trace_key(const SDL_KeyboardEvent& k);
    bool trace_mouse_down(const SDL_MouseButtonEvent& b);
    bool trace_mouse_motion(const SDL_MouseMotionEvent& m);  // (a drag over the tracks: a range; over the minimap: the window moved)
    void trace_mouse_up();
    bool trace_wheel(const SDL_MouseWheelEvent& w);
    std::string trace_dump(const std::string& what);
    // The time bus's (apptimebus.cpp): a trace tab's cursor, ns from the
    // trace's start (false: still being read, or not read); and the cursor
    // moved there.
    static bool trace_cursor(const Doc& d, i64* ns);
    static bool trace_opened(const Doc& d, TraceOpen* out);  // (false: no trace's tab, still being read, or not of times)
    // And when its time 0 was by the wall clock (Unix ns), where its times
    // were the wall clock's (strace's, fs_usage's): false where not.
    static bool trace_origin(const Doc& d, i64* unix_ns);
    static void trace_go(Doc& d, i64 ns);
    // System calls on a timeline (appsystrace.cpp, G7): a command run in a
    // terminal under strace (Linux) or watched by fs_usage (a Mac's), its
    // trace opened in a tab when it ends; a running program's the same,
    // until Ctrl+C; a bpftrace program's numbers plotted as they come
    // (Linux). Each on the time bus by the wall clock.
    void systrace_pick();
    void systrace_run(const std::string& command);
    void systrace_attach_pick();
    void systrace_attach(i64 pid, const std::string& name);
    void bpftrace_pick();
    void bpftrace_run(const std::string& program, bool is_file);
    bool systrace_busy() const;   // (the tests: a run not yet ended, or bpftrace's output still being read)
    std::string systrace_dump();  // (the tests: the last command line, the plot's names)
    void prof_toggle_labels();
    // Time per line in the gutter: where the profile in the code timed each
    // line (line_profiler's), its text for a line ("1.24 s", its ink; "":
    // none), and whether the file has any (its column is there only then).
    static constexpr u32 kTimeCols = 9;
    bool prof_line_times(const Doc& d);
    std::string prof_line_time(const Doc& d, u64 line, u32* ink);
    u64 prof_line_gen(const Doc& d);  // (changes with them)

private:
    void job_listed();
    std::string target_kept(const std::string& program) const;  // (what target_again reads: JSON, its environment without the values)
    void job_kept(int status, const std::string& summary, const std::string& log, std::vector<struct RunResult> files);  // (the recording's run over, for Recent runs)
    void runs_listed();                                   // (what runs a kept profile again, and opens it)
    void rerun(const struct FeedRun& r);
    void prof_python_report(const std::string& said, const std::string& program, const std::string& profile, const std::string& folder);
    struct ProfUi;
    struct ProfNotes;  // (a file's labels and its lines' times)
    ProfNotes* prof_notes(const Doc& d);
    void prof_open(std::shared_ptr<Profile> p);
    std::string prof_kept_folder() const;
    void prof_list_kept();
    std::string prof_program(bool drawn = false);  // what Record runs: the one chosen, else the program the folder's build made
    std::string prof_keep(const std::shared_ptr<Profile>& p, const std::string& folder);
    void prof_open_kept(const std::string& path);
    void prof_thread(struct ProfView& v, int i);
    void prof_regrow(struct ProfView& v);  // (the tree shown made again: after another stretch, way up or function focused)
    void prof_filter_ask(u64 tab);         // "/": the functions whose names have what is typed
    void prof_filter(struct ProfView& v, const std::string& typed);
    void prof_relate(struct ProfView& v, u32 func);
    bool prof_view_key(struct ProfView& v, const SDL_KeyboardEvent& k);  // (the keys that choose what the tab shows)
    bool prof_input(const std::string& program, std::string* there);     // (the input file, as its machine has it; false, and said: not one the program can read)
    void prof_compare(std::shared_ptr<struct Profile> before, std::shared_ptr<struct Profile> after);
    void prof_narrow(struct ProfView& v);
    void prof_view_init(struct ProfView& v);
    void prof_flip(struct ProfView& v);
    void prof_relations(struct ProfView& v);
    void prof_do(u32 row);
    bool prof_hit(int px, int py, Pane** pane, Doc** doc, u32* row, u32* col);
    void prof_go_to(const Profile& p, u32 func);
    u64 prof_definition(const Doc& d, const ProfileFunc& f) const;
    void trace_paint(const struct TraceTab& t, u32 after, int left, int top);  // (its tracks in pixels, over their cells)
    void trace_go_source(struct TraceTab& t);
    void trace_calls_ask(u64 tab, int by, u64 t0, u64 t1);  // (by: a CallsBy, or -1: the best)
    void trace_calls_draw(u64 tab, int by, std::vector<std::string> modules, u64 t0, u64 t1);
    void trace_range_profile(struct TraceTab& t);
    bool trace_hit(int px, int py, Pane** pane, Doc** doc, u32* row, u32* col);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    PythonAccess& python_;
    PerfAccess& perf_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    ViewAccess& views_;
    WriteAccess& writes_;
    std::shared_ptr<struct TraceUi> traceui_;
    std::shared_ptr<struct SysUi> sysui_;
    void systrace_ended(const std::string& file, int status);
    std::shared_ptr<ProfUi> profui_;  // (before remote_: a recording on another machine ends when its connection does)
};

}  // namespace blit

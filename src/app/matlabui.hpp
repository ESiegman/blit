#pragma once
// The MATLAB blit keeps running (appmatlab.cpp) and what blit shows of it
// (appmatlabui.cpp: the command window, the workspace, the path, figures):
// shared by those, and by the notebook code that runs a script's %%
// sections in it (appnotebook.cpp).
#include <unistd.h>

#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "appmatlab.hpp"
#include "job.hpp"
#include "matlabsession.hpp"

namespace blit {

// The MATLAB kept running: started (on its own thread, Jobs') when a
// MATLAB file is open in a tab, the folder worked in is a MATLAB project,
// or blit's own MATLAB features are used, and nothing here ever waits for
// it; ready once it has written FOLDER/ready; asked to go a minute after
// the last is closed (unless blit's features have used it), or when blit
// quits.
struct MatlabFeature::MatlabUi {
    struct Shared {  // (the job's thread writes it)
        std::mutex mu;
        bool ended = false;
        int code = 0;
        std::string said;  // its last words, for why it ended before it was ready
        std::string out;   // what it wrote, not taken yet
        // (Another machine's, once started there: its input, its folder there, MATLAB's process once its ready file says.)
        int far_in = -1;
        std::string far_dir;
        long far_pid = 0;
    };
    // MATLAB on another machine, the project's (over SSH, through blit's
    // agent there, as a notebook's kernel is): started and read on a thread
    // of its own (appmatlab.cpp).
    struct Far;
    std::shared_ptr<Far> far;
    void far_end();
    std::string host;          // the machine it runs on ("" this one); dir is then ssh://host/..., `there` the same as MATLAB names it
    std::string there;
    std::string far_host, far_program = "?";  // (that machine's MATLAB, as looked for there: "" none; "?" not looked for yet)
    bool far_looking = false;
    u64 far_again_ns = 0;  // (it could not be looked for: not again before this, unless something is asked)
    Jobs jobs;
    u64 job = 0;
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    std::string dir;  // its folder (cache/matlab/session-PID)
    std::string program;
    bool octave = false;  // it is GNU Octave (octavesession.hpp), not MATLAB
    const char* name() const { return octave ? "Octave" : "MATLAB"; }
    std::string pinned;  // (blit.opt.matlab.release, as last pinned)
    bool ready = false;
    u64 started_ns = 0, unwanted_ns = 0, looked_ns = 0, ready_ns = 0;
    bool debugging = false;  // (at K>>, or at it before what was asked last)
    char last_sent = ' ';  // (what was written last: a question, "a", or what can move the debugger)
    u32 failed = 0;  // starts in a row that ended before it was ready (two: no more until what is open changes)
    u64 key = 0;     // what is open, as last looked at
    bool want = false;
    int in = -1;     // its input: FOLDER/in, a FIFO, held open here
    long pid = 0;    // MATLAB's process (its ready file says)
    MatlabStream stream;
    std::deque<MatlabSaid> heard;  // what it said, not yet given to whoever asked (behind a figure being copied from another machine)
    bool taking = false;           // (being given)
    enum Figure : u8 { kFigureNew, kFigureComing, kFigureHere } figure = kFigureNew;  // the first of them, if it is such a figure
    u32 fetching = 0;  // answers being read from another machine
    // Where it is: starting; at >> (idle); running a line blit wrote (or a
    // run's); at K>>, stopped in its debugger.
    enum At : u8 { kStarting, kIdle, kRunning, kStopped } at = kStarting;
    // What blit asks: a line written to its input (and code to FOLDER/ID.m
    // first), what it says back given to `each` as it comes, its end last.
    // `raw`: a debugger's command, unframed: done at the next prompt.
    struct Ask {
        std::string id, line, code;
        std::function<void(const MatlabSaid&)> each;
        bool raw = false;
    };
    std::deque<Ask> waiting;
    std::vector<Ask> running;  // (more than one only while stopped in the debugger: what runs at K>> is inside what stopped)
    u64 next = 0;
    u64 evals = 0;             // things run at its prompt, whose workspace they may have changed
    bool copy_due = false;     // a copy of its workspace was asked for while it was busy: the workspace counts as changed once it is not
    bool holding = false;      // FOLDER/busy is blit's: a run then has a MATLAB of its own
    bool interactive = false;  // blit's own features have used it (FOLDER/interactive): its workspace is theirs
    std::string in_root;       // the project whose folder it was last put in (and startup.m run)
    u64 busy_ns = 0;           // FOLDER/busy last looked at (busy_look)
    int busy_dead = 0, busy_done = 0;  // looks at which the run in it was gone, and MATLAB had said it was over
    bool interrupting = false;
    u64 interrupted_ns = 0;
    bool stop_error = false, stop_warning = false, stop_naninf = false;  // dbstop if error / warning / naninf, as set
    size_t frame = 0;   // the frame its debugger is in, from the innermost (Octave's, which does not say: dbup and dbdown counted)
    std::string where;  // stopped in the debugger: where ("solve (line 3)")

    // The command window: what was sent and what came back, and the line typed on.
    struct Said {
        std::string text;
        u8 style = 0;  // 0 plain, 2 an error, 3 the prompt's, 4 quieter (MATLAB's own)
        std::string link;  // a figure's picture, or a file:line, Enter goes to
    };
    u64 doc = 0;
    std::vector<Said> lines;
    size_t filled = 0;  // how many of them its tab has (0: all of it is to be made again)
    static constexpr std::string_view kStartingNote = " (starting: what is typed runs once it is ready)";  // (after the first line's name while it starts; gone once it is ready)
    std::string input;
    size_t cur = 0;
    std::vector<std::string> history;  // oldest first (kept in blit's cache: matlab/history)
    size_t hist = 0;
    std::string prefix;  // what Up and Down go through history with: the line as typed before the first Up
    bool history_read = false;
    bool typing = true;

    // The workspace's tab, asked again after each command or section.
    u64 vars_doc = 0;
    bool vars_due = false, vars_asked = false;
    std::map<std::string, std::string> sizes;  // each variable's size, as last listed ("3x4x2")
    u64 path_doc = 0, shadow_doc = 0;
    bool figures_asked = false;  // (the Plots tab's new limits: asked of it, not answered yet)
    bool figures_again = false;  // (and more of them since)

    MatlabUi();
    ~MatlabUi();
};

}  // namespace blit

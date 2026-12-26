#pragma once
// MatlabAccess: MATLAB: its console and helper, its session (its process,
// release, workspace, a line evaluated, interrupted, restarted), its figures
// and plots.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct MatlabSaid;      // (matlabsession.hpp)

class MatlabAccess {
public:
    virtual ~MatlabAccess() = default;

    // A line run in MATLAB's console (shown: echoed there; `ended` given its
    // status), made the first time.
    virtual void matlab_command(const std::string& line, bool shown, std::function<void(int status)> ended) = 0;

    // A question of blit's MATLAB helper (matlab.hpp), its JSON answer or
    // why there is none given to `done`.
    virtual void matlab_question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string& json, const std::string& why)> done) = 0;

    // MATLAB's console opened (MATLAB started if it is not running); the
    // process MATLAB runs in (0 or less: not known).
    virtual void matlab_console() = 0;
    virtual long matlab_pid() = 0;

    // MATLAB's failed test's difference shown.
    virtual void matlab_test_diff_show(const std::string& name, const std::string& message) = 0;

    // MATLAB's figures drawn again for the Plots tab (pid: the process the
    // figure is of; nothing if it is not blit's MATLAB).
    virtual void matlab_figure_asked(long pid) = 0;

    // blit's MATLAB's process, when it runs here (0: none started, or it is
    // another machine's).
    virtual long matlab_pid_here() = 0;

    // Whether the project's build runs MATLAB (a run configuration or task of its).
    virtual bool build_has_matlab() = 0;

    // The figure the Plots tab shows (appplots.hpp): its name, its process, its
    // picture's file and its title (false: none).
    virtual bool plots_current(std::string* name, long* pid, std::string* path, std::string* title) = 0;

    // The MATLAB release the settings pin (blit.opt.matlab.release; "": none),
    // as .blit/init.lua now says.
    virtual void matlab_release_set(const std::string& release) = 0;

    // blit's MATLAB (appmatlab.hpp): its workspace shown, code run at its prompt
    // (what it says given to `each`: its id), interrupted, started again, what
    // the tests are told of it, and its workspace's variables asked for again.
    virtual void matlab_workspace() = 0;

    // A variable of it, or an expression there, opened as a table.
    virtual void matlab_value(const std::string& expr) = 0;

    virtual std::string matlab_eval(const std::string& code, std::function<void(const MatlabSaid&)> each) = 0;

    virtual void matlab_interrupt() = 0;

    virtual void matlab_restart() = 0;

    virtual std::string matlab_dump() = 0;

    virtual void matlab_vars_stale() = 0;

    // The command, section or script it is running, its first line ("": none);
    // whether it is at its prompt with nothing asked of it (false: not
    // started, too).
    virtual std::string matlab_running() = 0;
    virtual bool matlab_idle() = 0;
    // Its workspace copied for a run elsewhere (live values): a number that
    // changes with each thing run at its prompt (0: there is no workspace of
    // the user's here to copy), and those of `names` it has written to a
    // MAT-file (none over 64 MB), its search path beside it. False: it is
    // busy, and was not asked.
    virtual u64 matlab_workspace_stamp() = 0;
    virtual bool matlab_workspace_copy(const std::string& file, const std::string& paths, const std::vector<std::string>& names, std::function<void(bool ok)> done) = 0;
};

}  // namespace blit

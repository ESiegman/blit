#pragma once
// What crash dumps in a task's or a run's output are decoded with
// (appcrash.cpp, over crashscan.hpp): the ELF of the run configuration's
// board, else the newest the build made, and the program's own panic
// formats: a feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <string>
#include <vector>

#include "buildaccess.hpp"
#include "crashscan.hpp"
#include "debugaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CrashFeature {
public:
    CrashFeature(Workspace& workspace, BuildAccess& build, TaskRunner& tasks, Status& status, DebugAccess& debug)
        : workspace_(workspace), build_(build), tasks_(tasks), status_(status), debug_(debug) {}
    CrashOptions options(const BuildTask* task, const std::string& cmd);
    CrashOptions options_of(const BuildTask* config);  // (that run configuration's alone; none: the newest ELF, no patterns)
    // A core dump a board wrote into a terminal: kept in the project's
    // state (the newest 20), and offered to the debugger.
    void core_came(std::string text);
    // The ELFs a dump may be of, likeliest first: the board's of the run
    // configuration, then those under the folder, newest first (found by
    // what is given back, on a worker).
    std::function<std::vector<std::string>()> elfs();

private:
    Workspace& workspace_;
    BuildAccess& build_;
    TaskRunner& tasks_;
    Status& status_;
    DebugAccess& debug_;
};

}  // namespace blit

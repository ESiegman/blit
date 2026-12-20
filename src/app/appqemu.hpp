#pragma once
// "Debug the firmware under QEMU…", "Record the firmware under QEMU" and
// "Replay a QEMU recording…" (appqemu.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "inputaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class QemuFeature {
public:
    QemuFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, InputAccess& input)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), input_(input) {}
    void record();  // "Record the firmware under QEMU": a run recorded to be stepped back through
    void debug_pick();  // "Debug the firmware under QEMU…": an ELF and a machine chosen, a run configuration written for it, F5
    void replay_pick();  // "Replay a QEMU recording…": the newest first, chosen when there are more

private:
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    InputAccess& input_;
};

}  // namespace blit

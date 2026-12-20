#pragma once
// (apppgo.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class PgoFeature {
public:
    PgoFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}
    void run();              // PGO and BOLT for the run configuration's program  // (none: all of them; coverage: and what lines they ran)

private:
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
};

}  // namespace blit

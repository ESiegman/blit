#pragma once
// What the project's functions ask of their callers, and the calls that
// break it (appcontracts.cpp): the page and the findings in Problems. A
// feature of its own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class ContractsFeature {
public:
    ContractsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}
    // The page of the whole project, or of the file in front. The project is
    // read either way: a file's functions are called from other files.
    void show(bool front);

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    u64 problems_ = 0;
    bool busy_ = false;
};

}  // namespace blit

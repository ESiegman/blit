#pragma once
// "Show a Python program's asyncio tasks…" (apppyasync.cpp): a feature of
// its own, through the parts of AppCore it takes.
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class PyAsyncFeature {
public:
    PyAsyncFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void show();  // a running Python program's asyncio tasks

private:
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

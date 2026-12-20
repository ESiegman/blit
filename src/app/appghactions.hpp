#pragma once
// "CI: Check the workflows (actionlint)" and "CI: Run a workflow's job here
// (act)…" (appghactions.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include "bufferaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class GhActionsFeature {
public:
    GhActionsFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace) {}
    void check();    // actionlint
    void run_job();  // a workflow's job run here by act

private:
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

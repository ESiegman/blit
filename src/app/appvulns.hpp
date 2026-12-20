#pragma once
// "Check the packages for known vulnerabilities" (appvulns.cpp): a feature
// of its own, through the parts of AppCore it takes.
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class VulnsFeature {
public:
    VulnsFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void scan();            // known-vulnerable packages

private:
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    u64 problems_ = 0;  // (appvulns.cpp's rows)
};

}  // namespace blit

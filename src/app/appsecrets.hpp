#pragma once
// "Git: Scan the changes for secrets" (appsecrets.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class SecretsFeature {
public:
    SecretsFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, GitAccess& repo)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), repo_(repo) {}
    void scan();    // the changes looked at for keys and tokens: gitleaks, and blit's rules

private:
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    u64 problems_ = 0;
};

}  // namespace blit

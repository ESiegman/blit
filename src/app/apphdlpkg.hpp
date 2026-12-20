#pragma once
// "Show the HDL cores (FuseSoC, Bender)", "Make a simulation configuration
// from a core…" and "Fetch the HDL dependencies (bender, fusesoc)"
// (apphdlpkg.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class HdlPkgFeature {
public:
    HdlPkgFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void cores_show();       // FuseSoC's cores, Bender's packages
    void core_sim();         // a simulation configuration from a core's target
    void deps_fetch();       // bender update, fusesoc library update

private:
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

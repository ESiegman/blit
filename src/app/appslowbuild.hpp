#pragma once
// "Find what makes the build slow" (appslowbuild.cpp): the last Ninja
// build's critical path, its headers' costs, the files that take longer
// than they did, and what precompiled headers and unity builds would save,
// as a page in the Docs tab.
#include <string>

#include "docsaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class SlowBuildFeature {
public:
    SlowBuildFeature(PanelHost& panels, DocsAccess& pages, TaskRunner& tasks, Status& status, Workspace& workspace)
        : panels_(panels), pages_(pages), tasks_(tasks), status_(status), workspace_(workspace) {}
    // The last build in the project's folder (none there: the build folder
    // asked for), or in the build folder `dir`.
    void show(const std::string& dir = {});
    // (The tests: whether it is still being looked at.)
    bool busy() const { return busy_; }

private:
    PanelHost& panels_;
    DocsAccess& pages_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    bool busy_ = false;
    std::string said_;  // the note of what is timed now
};

}  // namespace blit

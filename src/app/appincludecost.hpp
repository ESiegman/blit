#pragma once
// "Show what the new #includes cost" (appincludecost.cpp): the #include
// lines added to the file in front and not saved yet, by the translation
// units that would read more for them and how long those take to compile, as
// a page in the Docs tab.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class IncludeCostFeature {
public:
    IncludeCostFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void show();
    // (The tests: whether it is still being worked out.)
    bool busy() const { return busy_; }

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    bool busy_ = false;
};

}  // namespace blit

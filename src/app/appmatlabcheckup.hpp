#pragma once
// "Run the MATLAB file in Octave too (what it lacks)", "Show what slows
// MATLAB's startup" and "Show the toolboxes and licences the project needs"
// (appmatlabcheckup.cpp; the pages are matlabreport.hpp's): a feature of its
// own, through the parts of AppCore it takes.
#include <string>

#include "bufferaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class MatlabCheckupFeature {
public:
    MatlabCheckupFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, MatlabAccess& matlab)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), matlab_(matlab) {}
    void both();     // the script in front run in MATLAB and in Octave, and what differs
    void startup();  // a start timed, step by step
    void needs();    // the project's products, installed and licensed or not
    bool idle() const { return !busy_; }

private:
    bool begin(const std::string& what);  // (false: one is under way)
    void end();
    void show(const std::string& title, const std::string& page);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    MatlabAccess& matlab_;
    bool busy_ = false;
    std::string said_;  // (the notice shown while it works)
};

}  // namespace blit

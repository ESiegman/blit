#pragma once
// "Capture a frame" under a Metal capture preset, and the Capture tab
// (appcapture.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <memory>

#include "buildaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CaptureFeature {
public:
    CaptureFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}
    bool busy() const { return busy_; }
    void frame();                        // a capture preset's "Capture a frame"
    void settle();  // (the tests: the capture waited for)

private:
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    bool busy_ = false;
};

}  // namespace blit

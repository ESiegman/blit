#pragma once
// "Show the values beside the function (projection boxes)", and beside a
// MATLAB script's lines (appproj.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "matlabaccess.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class ProjFeature {
public:
    ProjFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python, MatlabAccess& matlab, FrameAccess& frame)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), python_(python), matlab_(matlab), frame_(frame) {}
    ~ProjFeature();
    ProjFeature(const ProjFeature&) = delete;
    ProjFeature& operator=(const ProjFeature&) = delete;
    void toggle();
    void tick();
    int wait_ms() const;
    void marks(FrameDesc& fd);
    std::string dump();

private:
    struct ProjUi;
    ProjUi& ui();
    void run();
    void off();
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    MatlabAccess& matlab_;
    FrameAccess& frame_;
    std::shared_ptr<ProjUi> proj_;
    std::vector<GridNote> notes_[kMaxViews];
};

}  // namespace blit

#pragma once
// A simulation with checkpoints (appcheckpoint.cpp, simcheckpoint.hpp): run
// from the start saving the design's state at chosen times, and after a
// change to the design run again from the last one before the waves' cursor:
// a feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>

#include "buildaccess.hpp"
#include "common.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CheckpointFeature {
public:
    CheckpointFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools);
    ~CheckpointFeature();
    void run();      // "Run the simulation with checkpoints…"
    void restart();  // "Restart the simulation from the checkpoint before the cursor"
    void choose();   // "Restart the simulation from a checkpoint…"
    void check();    // "Check the restarted simulation against a full run"
    void show();     // "Show the simulation's checkpoints"
    bool busy() const;

private:
    struct CheckpointUi;
    struct Ready;
    using ReadyPtr = std::shared_ptr<Ready>;
    bool find(Ready* r, bool said);
    void prepare(bool said, std::function<void(ReadyPtr)> then);
    void record(const ReadyPtr& r);
    void from(const ReadyPtr& r, const std::string& state);
    void before_cursor(bool saved);
    void launch(const ReadyPtr& r);
    void ended(const ReadyPtr& r, int status);
    void read(const ReadyPtr& r, int status);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    std::unique_ptr<CheckpointUi> ui_;
};

}  // namespace blit

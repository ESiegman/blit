#pragma once
// "Record the board's current with a PPK2…", "Stop recording the PPK2" and
// "Show the energy per region (the PPK2's logic inputs)" (appppk2.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Ppk2Feature {
public:
    Ppk2Feature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices);
    void record();
    void stop();
    void done();
    void energy();
    bool busy() const;  // (its helper starting, or a dump written to: its tab reads on, once it is on show)

private:
    struct Ppk2Ui;
    void start(bool source, int mv);
    DeviceClaim claim() const;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    std::shared_ptr<Ppk2Ui> ui_;
    bool adding_up_ = false;  // (a recording's energy, on a worker)
};

}  // namespace blit

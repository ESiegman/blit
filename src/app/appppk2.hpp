#pragma once
// "Record the board's current with a PPK2…", "Stop recording the PPK2",
// "Show the energy per region (the PPK2's logic inputs)" and "Save the PPK2
// recording as CSV…" (appppk2.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include <array>
#include <memory>
#include <string>

#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class Ppk2Feature {
public:
    Ppk2Feature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, WriteAccess& writes);
    void record();
    void stop();
    void done();
    void energy();
    void save_csv();
    bool busy() const;  // (its helper starting, or a dump written to: its tab reads on, once it is on show)

private:
    struct Ppk2Ui;
    void start(bool source, int mv);
    DeviceClaim claim() const;
    std::string last_recording();  // (this session's, else the newest in blit's cache; "" none, said)
    std::array<std::string, 8> input_names() const;  // the inputs, as the run configuration's board names them
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    WriteAccess& writes_;
    std::shared_ptr<Ppk2Ui> ui_;
    bool adding_up_ = false;  // (a recording's energy, on a worker)
    bool saving_ = false;     // (its CSV, on a worker)
};

}  // namespace blit

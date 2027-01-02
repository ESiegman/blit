#pragma once
// The Devices tab ("Show the devices", appdevices.cpp): every probe, FPGA
// cable, serial port, meter and instrument on this machine and on others,
// which run configurations they are the boards of, and who is using each
// (devicelist.hpp), with what can be done to one: a feature of its own,
// through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "boardaccess.hpp"
#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct DeviceBoard;
struct DeviceHost;
struct DeviceRow;

class DevicesFeature {
public:
    DevicesFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                   BoardAccess& board, InputAccess& input, DeviceAccess& devices);
    void open();
    bool key(const SDL_KeyboardEvent& k);  // Enter, x, r, a
    bool busy() const;                     // a machine asked for by hand not yet heard from
    // Each time round the main loop while the tab is on show: the machines
    // looked at again as they are due, what blit itself uses put right.
    void tick();
    int wait_ms() const;  // (until the next look, -1 none)

    // A machine's devices, the programs that have them open, and which are
    // not this user's to open (a worker's call; `ms`: how long the last two
    // may take, left out after).
    static DeviceHost look_at(const std::string& host, int ms = 15'000);

private:
    struct DevicesUi;
    std::vector<std::string> machines() const;
    std::vector<DeviceBoard> boards() const;
    void look(bool all);
    void ask_fpga(const std::string& host);
    void fpga_asked(const std::string& host);
    void fill(bool quiet = false);
    const DeviceRow* row() const;
    void act();
    void let_go(const DeviceRow& r);
    void add_machine();
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    InputAccess& input_;
    DeviceAccess& devices_;
    std::shared_ptr<DevicesUi> ui_;  // (made the first time)
};

}  // namespace blit

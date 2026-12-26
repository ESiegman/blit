#pragma once
// "Show the ILA" and "Show the VIO probes" (appila.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "deviceaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class IlaFeature {
public:
    IlaFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, HdlAccess& hdl_tools, DeviceAccess& devices);
    void show(bool vio = false, std::function<void(bool ok)> then = {});  // (then: once the ILA is read)
    int wait_ms() const;
    void tick();
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump();
    // Tcl for the FPGA on the board (another feature's: a bus bridge), run in
    // the session that holds its cable, connected first if it is not; its
    // answer, or why there is none.
    void hw_tcl(const std::string& tcl, std::function<void(bool ok, const std::string& text)> then);
    // Its probes that a trigger can compare (none: not
    // connected); and the ILA armed with a trigger state machine: the tab
    // shown, the program made for those probes once they are known (false,
    // and why, if it cannot be), waited for, its capture opened
    // (`done`: its file).
    std::vector<TrigSignal> probes() const;
    using Program = std::function<bool(const std::vector<TrigSignal>& probes, std::string* text, std::string* why)>;
    void run_program(const std::string& name, u32 minutes, Program make, std::function<void(const std::string& capture)> done = {});

private:
    struct IlaUi;
    void project(const std::string& root);
    void read(bool connect, std::function<void(bool ok)> then = {}, bool failed = false);  // (failed: after a change that did, whose error stays on show)
    void send_set(const std::string& tcl);  // (a change sent to Vivado, then the state read again)
    void capture(bool now, const std::string& program = {}, std::function<void(const std::string& capture)> done = {});  // (program: a trigger state machine's file)
    bool taken();  // (it waits for its trigger, or the cable is lent: said)
    DeviceClaim claim() const;
    void let_go(std::function<void(std::string why)> gone);
    void program();
    void fill(i64 line);
    bool doc(const Doc& d) const;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    DeviceAccess& devices_;
    std::shared_ptr<IlaUi> ui_;
};

}  // namespace blit

#pragma once
// "Show the ILA" and "Show the VIO probes" (appila.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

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
    void show(bool vio = false);
    int wait_ms() const;
    void tick();
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump();
    // Tcl for the FPGA on the board (another feature's: a bus bridge), run in
    // the session that holds its cable, connected first if it is not; its
    // answer, or why there is none.
    void hw_tcl(const std::string& tcl, std::function<void(bool ok, const std::string& text)> then);

private:
    struct IlaUi;
    void project(const std::string& root);
    void read(bool connect, std::function<void(bool ok)> then = {});
    void send_set(const std::string& tcl);  // (a change sent to Vivado, then the state read again)
    void capture(bool now);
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

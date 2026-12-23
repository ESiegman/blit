#pragma once
// A design's registers and its bus (appbusregs.cpp): from a C macro to the
// hardware register it names and back, and registers read and written over
// a JTAG bus bridge: a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "busbridge.hpp"
#include "deviceaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "regspace.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class BusRegsFeature {
public:
    BusRegsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, DeviceAccess& devices);
    ~BusRegsFeature();
    void show();        // "Read and write registers over the bus"
    void hardware();    // "Go to the hardware register"
    void firmware();    // "Go to the firmware that uses the register"
    void edit_maps();   // "Edit the register maps and the bus bridge"
    // The project's registers for the waves (false: being read, and the waves
    // looked at again once they are); one of them gone to, by its name.
    bool registers(std::shared_ptr<const RegSpace>* space);
    void go(const std::string& name, bool firmware);
    void when_read(std::function<void(std::shared_ptr<const RegSpace>)> then);
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump() const;

private:
    struct BusUi;
    struct Found;
    void look(std::function<void()> then);
    void at_cursor(std::function<void(Found)> then);
    void go_hardware(Found f);
    void go_firmware(Found f);
    void fill(i64 line);
    void read(const std::vector<RegSpace::At>& regs, const std::string& after = {});  // (after: said once they are read)
    void write_ask(RegSpace::At at, const SvdField* f);
    void write(RegSpace::At at, const SvdField* f, u64 value);
    void talk(std::vector<BusWord> words, std::function<void(std::vector<BusWord>, const std::string& why)> then);
    void talked(std::vector<BusWord> words, const std::string& why);
    void next();
    void choose_bridge(std::function<void()> then);
    void start_server();
    bool config_change(const std::function<void(RegConfig&)>& change);
    void say(const std::string& text, bool error = false);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    DeviceAccess& devices_;
    std::unique_ptr<BusUi> ui_;
};

}  // namespace blit

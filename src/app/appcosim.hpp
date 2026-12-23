#pragma once
// Firmware against the simulated design (appcosim.cpp, cosim.hpp): a
// project's co-simulations set up, run, and debugged with the waves stopped
// where the firmware is: a feature of its own, through the parts of AppCore
// it takes.
#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "hdlaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "wavefollow.hpp"
#include "workspace.hpp"

namespace blit {

class CosimFeature {
public:
    CosimFeature(BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                 HdlAccess& hdl_tools, TermAccess& terms, DebugAccess& debug);
    ~CosimFeature();
    void run();        // "Co-simulate the firmware and the design"
    void debug();      // "Debug the firmware against the simulated design"
    void set_up();     // "Set up a co-simulation for a module…"
    void choose();     // "Choose the co-simulation…"
    void edit();       // "Edit the co-simulations"
    void stop_when();  // "Stop the firmware when the design does…"
    void waves_read();  // (more of a dump has been read: the cursor put where the firmware stopped, once it is there)
    bool busy() const;
    bool simulating() const;  // (a debugged one's simulator still runs)
    std::string dump() const;

private:
    struct CosimUi;
    struct Ready;
    struct SetUp;
    std::string local_root();
    bool read(struct Cosims* all, std::string* root);
    bool write(const std::string& root, const Cosims& all);
    void prepare(std::function<void(const Ready&)> then);
    void make(std::shared_ptr<Ready> r, std::function<void(const Ready&)> then);
    void fresh(const Ready& r);
    void start(const Ready& r);
    void stopped(const std::string& answer);
    void set_up_module(const std::string& module);
    void set_up_firmware(std::shared_ptr<SetUp> s);
    void set_up_registers(std::shared_ptr<SetUp> s);
    void set_up_done(const SetUp& s);
    BufferAccess& docs_;
    LayoutAccess& layout_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    TermAccess& terms_;
    DebugAccess& debug_;
    WaveFollow follow_;
    std::unique_ptr<CosimUi> ui_;
};

}  // namespace blit

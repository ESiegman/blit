#pragma once
// RTL and its testbench debugged line by line (appsimdebug.cpp, simdap.cpp):
// a simulation configuration run in the debugger, its waves beside the source
// and their cursor where it stops: a feature of its own, through the parts of
// AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "hdlaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class WaveFollow;

class SimDebugFeature {
public:
    SimDebugFeature(BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools, DebugAccess& debug);
    ~SimDebugFeature();
    void ask();         // "Debug the simulation line by line…"
    bool start_here();  // (F5 on an HDL file with nothing else chosen; false: the project says no simulation)
    void step_clock();  // "Step to the next clock edge"
    void waves_read();  // (more of a dump has been read: the cursor put where the simulation stopped, once it is there)
    bool busy() const;
    std::string dump() const;

private:
    void start(const std::string& root, const std::string& test, const std::string& seed);
    void stopped(u64 ps, const std::string& waves, bool making);
    DebugAccess& debug_;
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::unique_ptr<WaveFollow> follow_;
    std::string typed_;  // the last test and seed
    bool making_ = false;  // the waves as far as the last stop are still being made (GHDL's)
};

}  // namespace blit

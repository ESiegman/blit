#pragma once
// "Run the SPICE netlist (ngspice)" (appspice.cpp, over spice.hpp): a
// feature of its own, through the parts of AppCore it takes.
#include <map>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class SpiceFeature {
public:
    SpiceFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status) {}
    void run();  // the netlist in front run by ngspice: the wave tab, a page

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    std::map<std::string, u64> runs_;  // by raw file: how often it was run (one that ended before the last is not shown)
};

}  // namespace blit

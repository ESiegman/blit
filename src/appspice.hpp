#pragma once
// "Run the SPICE netlist (ngspice)" (appspice.cpp, over spice.hpp): a
// feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class SpiceFeature {
public:
    explicit SpiceFeature(AppCore& core) : core_(core) {}
    void run();  // the netlist in front run by ngspice: the wave tab, a page

private:
    AppCore& core_;
};

}  // namespace blit

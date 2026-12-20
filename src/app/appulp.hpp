#pragma once
// "Show the ULP programs (ESP-IDF)" and "Watch the ULP's variables live"
// (appulp.cpp, over ulp.hpp): a feature of its own, through the parts of
// AppCore it takes.
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct UlpReport;

class UlpFeature {
public:
    UlpFeature(PanelHost& panels, Status& status, Workspace& workspace, DebugAccess& debug)
        : panels_(panels), status_(status), workspace_(workspace), debug_(debug) {}
    void show();   // the ESP-IDF project's ULP programs, their variables and memory
    void watch();  // their shared variables in the live watch

private:
    bool read(UlpReport* r);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
};

}  // namespace blit

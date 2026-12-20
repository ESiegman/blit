#pragma once
// "Show the RTOS timeline (SystemView)" and "Restart the SystemView recording"
// (appsysview.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "panelhost.hpp"
#include "status.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

class SysviewFeature {
public:
    SysviewFeature(PanelHost& panels, Status& status, Workspace& workspace, TermAccess& terms)
        : panels_(panels), status_(status), workspace_(workspace), terms_(terms) {}
    void show();     // "Show the RTOS timeline (SystemView)"
    void restart();  // "Restart the SystemView recording"

private:
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    TermAccess& terms_;
};

}  // namespace blit

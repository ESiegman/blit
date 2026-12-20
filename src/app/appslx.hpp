#pragma once
// "Show the Simulink model" and "Run the Simulink model (sim)"
// (appslx.cpp): a feature of its own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class SlxFeature {
public:
    SlxFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, MatlabAccess& matlab)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), matlab_(matlab) {}
    void show();  // a Simulink model's systems, read without Simulink
    void run();   // sim() in MATLAB, its logged signals plotted

private:
    void pick(std::function<void(const std::string&)> then);  // the .slx in front, else the project's
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    MatlabAccess& matlab_;
};

}  // namespace blit

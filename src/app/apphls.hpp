#pragma once
// "Run the HLS C simulation", "Run HLS synthesis" and "Run the HLS C/RTL
// co-simulation" (apphls.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class HlsFeature {
public:
    HlsFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, LspAccess& code)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), code_(code) {}
    void clangd();              // a .clangd for an HLS project, with Vitis's include folder
    void step(int which);  // (HlsStep: 0 C simulation, 1 synthesis, 2 co-simulation)
    void show();

private:
    void show_in(const std::string& dir);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
};

}  // namespace blit

#pragma once
// "Check the GPU kernels' memory accesses (Omniprobe)…" and "Open an
// Omniprobe report of the GPU's memory accesses…" (appomniprobe.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class OmniprobeFeature {
public:
    OmniprobeFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build)
        : panels_(panels), status_(status), workspace_(workspace), build_(build) {}
    void check();
    void ended(const std::string& dir, const std::string& name, int status);
    void open_pick();

private:
    void run(const std::string& command, const std::string& cwd);
    void open(const std::string& path);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
};

}  // namespace blit

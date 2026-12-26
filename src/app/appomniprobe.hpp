#pragma once
// "Check the GPU kernels' memory accesses (Omniprobe)…" and "Open an
// Omniprobe report of the GPU's memory accesses…" (appomniprobe.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class ToolReport;

class OmniprobeFeature {
public:
    OmniprobeFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build);
    ~OmniprobeFeature();
    void check();
    void ended(const std::string& dir, const std::string& name, int status);
    void open_pick();

private:
    void open(const std::string& path);
    PanelHost& panels_;
    Status& status_;
    std::unique_ptr<ToolReport> tool_;  // (how it is run, and its report)
};

}  // namespace blit

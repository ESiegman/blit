#pragma once
// "Profile with Coz: which lines would speed the program up (causal
// profiling)…" and "Open a Coz profile…" (appcoz.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class CozFeature {
public:
    CozFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build)
        : panels_(panels), status_(status), workspace_(workspace), build_(build) {}
    void profile();
    void ended(const std::string& dir, const std::string& name, int status);
    void open_pick();
    void open(const std::string& path);

private:
    void run(const std::string& command, const std::string& cwd);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
};

}  // namespace blit

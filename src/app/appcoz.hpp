#pragma once
// "Profile with Coz: which lines would speed the program up (causal
// profiling)…" and "Open a Coz profile…" (appcoz.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class ToolReport;

class CozFeature {
public:
    CozFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build);
    ~CozFeature();
    void profile();
    void ended(const std::string& dir, const std::string& name, int status);
    void open_pick();
    void open(const std::string& path);

private:
    Status& status_;
    std::unique_ptr<ToolReport> tool_;  // (how it is run, and its report)
};

}  // namespace blit

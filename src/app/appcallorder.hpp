#pragma once
// "Git: Review the changes in call order…" and "Git: Mark a function of the
// review as reviewed (on or off)…" (appcallorder.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include "debugaccess.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class CallOrderFeature {
public:
    CallOrderFeature(PanelHost& panels, Status& status, Workspace& workspace, GitAccess& repo, DebugAccess& debug)
        : panels_(panels), status_(status), workspace_(workspace), repo_(repo), debug_(debug) {}
    void pick();                       // "Git: Review the changes in call order…"
    void mark();                       // "Git: Mark a function of the review as reviewed (on or off)…"

private:
    void show(const std::string& rev);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    DebugAccess& debug_;
};

}  // namespace blit

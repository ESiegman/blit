#pragma once
// "Add a folder beside the project…", "Remove a folder added beside the
// project…" and "Open a folder in a new window…" (appprojects.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class FoldersFeature {
public:
    FoldersFeature(PanelHost& panels, Status& status, Workspace& workspace) : panels_(panels), status_(status), workspace_(workspace) {}
    void add();     // "Add a folder beside the project…"
    void remove();  // "Remove a folder added beside the project…"
    void window();  // "Open a folder in a new window…"

private:
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

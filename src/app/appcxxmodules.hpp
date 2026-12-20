#pragma once
// "Show the C++ module graph" and "Go to the imported module"
// (appcxxmodules.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class CxxModulesFeature {
public:
    CxxModulesFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace) {}
    void show();     // the C++20 module graph
    void go();        // the interface the import at the cursor names

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

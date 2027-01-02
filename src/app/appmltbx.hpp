#pragma once
// "Package the MATLAB toolbox (.mltbx)", "Show what the MATLAB function needs
// (files and toolboxes)" and "Generate C from the MATLAB function (MATLAB
// Coder)…" (appmltbx.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include "bufferaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class MatlabToolsFeature {
public:
    MatlabToolsFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, MatlabAccess& matlab, WriteAccess& writes)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), matlab_(matlab), writes_(writes) {}
    void toolbox_package();  // the project packaged as an .mltbx by MATLAB
    void depends();          // the files and toolboxes the function in front needs
    void codegen();          // MATLAB Coder's C for the function in front
    void toolbox_install();  // a MATLAB product added with mpm (install.hpp's "matlab:" keys)

private:
    void codegen_handoff(const std::string& folder, const std::string& fn);  // that C copied into a firmware project
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    MatlabAccess& matlab_;
    WriteAccess& writes_;
};

}  // namespace blit

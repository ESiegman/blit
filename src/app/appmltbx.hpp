#pragma once
// "Package the MATLAB toolbox (.mltbx)", "Show what the MATLAB function
// needs (files and toolboxes)" and "Generate C from the MATLAB function
// (MATLAB Coder)…" (appmltbx.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class MatlabToolsFeature {
public:
    explicit MatlabToolsFeature(AppCore& core) : core_(core) {}
    void toolbox_package();  // the project packaged as an .mltbx by MATLAB
    void depends();          // the files and toolboxes the function in front needs
    void codegen();          // MATLAB Coder's C for the function in front
    void toolbox_install();  // a MATLAB product added with mpm (install.hpp's "matlab:" keys)

private:
    void codegen_handoff(const std::string& folder, const std::string& fn);  // that C copied into a firmware project
    AppCore& core_;
};

}  // namespace blit

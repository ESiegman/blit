#pragma once
// "Show the HDL cores (FuseSoC, Bender)", "Make a simulation configuration
// from a core…" and "Fetch the HDL dependencies (bender, fusesoc)"
// (apphdlpkg.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class HdlPkgFeature {
public:
    explicit HdlPkgFeature(AppCore& core) : core_(core) {}
    void cores_show();       // FuseSoC's cores, Bender's packages
    void core_sim();         // a simulation configuration from a core's target
    void deps_fetch();       // bender update, fusesoc library update

private:
    AppCore& core_;
};

}  // namespace blit

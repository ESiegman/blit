#pragma once
// "Check the TrustZone images (secure and non-secure)…" (apptrustzone.cpp):
// a feature of its own, through the parts of AppCore it takes.
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class TrustZoneFeature {
public:
    TrustZoneFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build)
        : panels_(panels), status_(status), workspace_(workspace), build_(build) {}
    void check_show();  // a TrustZone project's secure and non-secure images checked against each other

private:
    void check_files(const std::string& first, const std::string& second);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
};

}  // namespace blit

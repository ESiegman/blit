#pragma once
// "Check the TrustZone images (secure and non-secure)…" (apptrustzone.cpp):
// a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class TrustZoneFeature {
public:
    explicit TrustZoneFeature(AppCore& core) : core_(core) {}
    void check_show();  // a TrustZone project's secure and non-secure images checked against each other

private:
    void check_files(const std::string& first, const std::string& second);
    AppCore& core_;
};

}  // namespace blit

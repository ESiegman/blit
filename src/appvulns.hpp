#pragma once
// "Check the packages for known vulnerabilities" (appvulns.cpp): a feature
// of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class VulnsFeature {
public:
    explicit VulnsFeature(AppCore& core) : core_(core) {}
    void scan();            // known-vulnerable packages

private:
    AppCore& core_;
    u64 problems_ = 0;  // (appvulns.cpp's rows)
};

}  // namespace blit

#pragma once
// "Git: Scan the changes for secrets" (appsecrets.cpp): a feature of its
// own, through AppCore.
#include "appcore.hpp"

namespace blit {

class SecretsFeature {
public:
    explicit SecretsFeature(AppCore& core) : core_(core) {}
    void scan();    // the changes looked at for keys and tokens: gitleaks, and blit's rules

private:
    AppCore& core_;
    u64 problems_ = 0;
};

}  // namespace blit

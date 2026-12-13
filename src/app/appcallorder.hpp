#pragma once
// "Git: Review the changes in call order…" and "Git: Mark a function of the
// review as reviewed (on or off)…" (appcallorder.cpp): a feature of its
// own, through AppCore.
#include "appcore.hpp"

namespace blit {

class CallOrderFeature {
public:
    explicit CallOrderFeature(AppCore& core) : core_(core) {}
    void pick();                       // "Git: Review the changes in call order…"
    void mark();                       // "Git: Mark a function of the review as reviewed (on or off)…"

private:
    void show(const std::string& rev);
    AppCore& core_;
};

}  // namespace blit

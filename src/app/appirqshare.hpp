#pragma once
// "Show which interrupts and tasks share which globals" (appirqshare.cpp):
// a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class IrqShareFeature {
public:
    explicit IrqShareFeature(AppCore& core) : core_(core) {}
    void show();

private:
    AppCore& core_;
};

}  // namespace blit

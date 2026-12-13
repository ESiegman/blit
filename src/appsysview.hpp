#pragma once
// "Show the RTOS timeline (SystemView)" and "Restart the SystemView
// recording" (appsysview.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class SysviewFeature {
public:
    explicit SysviewFeature(AppCore& core) : core_(core) {}
    void show();     // "Show the RTOS timeline (SystemView)"
    void restart();  // "Restart the SystemView recording"

private:
    AppCore& core_;
};

}  // namespace blit

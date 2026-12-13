#pragma once
// "Show a USB device's descriptors…" (appusbdesc.cpp): a feature of its
// own, through AppCore.
#include "appcore.hpp"

namespace blit {

class UsbDescFeature {
public:
    explicit UsbDescFeature(AppCore& core) : core_(core) {}
    void pick();

private:
    void show(const struct UsbDevice& dev);
    AppCore& core_;
};

}  // namespace blit

#pragma once
// "Show a USB device's descriptors…" (appusbdesc.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class UsbDescFeature {
public:
    UsbDescFeature(PanelHost& panels, Status& status, BuildAccess& build) : panels_(panels), status_(status), build_(build) {}
    void pick();

private:
    void show(const struct UsbDevice& dev);
    PanelHost& panels_;
    Status& status_;
    BuildAccess& build_;
};

}  // namespace blit

#pragma once
// "Show a USB device's descriptors…" (appusbdesc.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class UsbDescFeature {
public:
    UsbDescFeature(PanelHost& panels, Status& status, BuildAccess& build, TaskRunner& tasks) : panels_(panels), status_(status), build_(build), tasks_(tasks) {}
    void pick();
    // (root: the folder whose machine it is plugged into, "" for this one.)
    void show(const struct UsbDevice& dev, const std::string& root = {});

private:
    PanelHost& panels_;
    Status& status_;
    BuildAccess& build_;
    TaskRunner& tasks_;
    void listed(const std::string& root, std::vector<struct UsbDevice> all);
};

}  // namespace blit

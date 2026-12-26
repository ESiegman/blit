#pragma once
// "Scan for BLE devices…" (appble.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>

#include "bufferaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class BleEnding;  // (bleending.hpp)
struct BleHelperAt;

class BleFeature {
public:
    BleFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, DeviceAccess& devices);
    ~BleFeature();
    void scan();
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    void sequence();  // the exchange with the device as a sequence diagram

private:
    struct BleUi;
    bool helper_ready(BleHelperAt* at);
    void connect(const std::string& addr, const std::string& name);
    DeviceClaim claim(const std::string& addr, const std::string& name) const;
    void fill();
    void command(const std::string& line);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    DeviceAccess& devices_;
    std::shared_ptr<BleUi> ui_;
    std::unique_ptr<BleEnding> ending_;  // the device before, on its way
};

}  // namespace blit

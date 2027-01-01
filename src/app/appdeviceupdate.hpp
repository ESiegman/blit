#pragma once
// Device updates (appdeviceupdate.cpp): the images on a device that boots
// with MCUboot, listed, sent, tried, kept and rolled back over its serial
// port or Bluetooth (smpsession.hpp), in a tab of their own. A feature of
// its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class BleEnding;  // (bleending.hpp)
struct SerialConfig;
struct SerialPortId;
struct SmpImage;

class DeviceUpdateFeature {
public:
    DeviceUpdateFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices);
    ~DeviceUpdateFeature();
    DeviceUpdateFeature(const DeviceUpdateFeature&) = delete;
    DeviceUpdateFeature& operator=(const DeviceUpdateFeature&) = delete;

    void open();       // "Device images and updates…": a device chosen, its images shown
    void open_on(const SerialPortId& id);  // the same on a port chosen already (the Devices tab)
    void update();     // "Update the device…": an image sent, and tried
    void confirm();    // the one that runs kept
    void roll_back();  // back to the other
    void done();       // (Wake::kDeviceUpdate: the link brought something, or time has passed)
    void sync();       // each frame: the device let go of once its tab is closed
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);

private:
    struct Ui;
    void pick();
    void scan();
    void typed(const std::string& text);
    void serial(const SerialPortId& id, const SerialConfig& config);
    void ble(const std::string& addr, const std::string& name);
    void ble_start();
    void begin(const std::string& name, const std::string& link);
    void let_go();
    void pump();
    void pump_link(u64 now);
    void fill();
    bool may(const char* what);  // connected, and hardware may be written to
    void did(const std::string& why);
    void send_file(bool only_send);
    void send(const std::string& path, bool only_send);
    u32 image_here() const;
    const SmpImage* row_here() const;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    std::shared_ptr<Ui> ui_;
    std::unique_ptr<BleEnding> ending_;  // a BLE device let go of, on its way
    int asked_ = 0;             // ports being listed, a scan under way
    bool then_update_ = false;  // ("Update the device…" with none connected: once one is)
};

}  // namespace blit

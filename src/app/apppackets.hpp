#pragma once
// "Build and send packets", "Send a packet…", "Run a packet sequence…"
// (apppackets.cpp): .blit/packets.json's packets in a tab, their fields'
// values changed there, sent over a serial port, a CAN bus or SPI, and its
// sequences run against a device: a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class HwGate;
struct PacketSequence;

class PacketsFeature {
public:
    PacketsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, PythonAccess& python);
    ~PacketsFeature();
    void show();           // "Build and send packets"
    void send_pick();      // "Send a packet…"
    void sequence_pick();  // "Run a packet sequence…"
    void stop();           // "Stop the packet sequence"
    bool key(const SDL_KeyboardEvent& k);
    void sync();           // each frame: its file read again when it has changed, its links let go of with its tab
    void done();           // (Wake::kPackets: a link brought something, or time has passed)
    bool busy() const;     // a packet or a sequence under way

private:
    struct Ui;
    struct Row;
    bool load();    // the file, as it is now (false: there is none, and one was offered)
    std::string path() const;
    void offer();
    void send(const std::string& packet);
    void run(PacketSequence s, bool one);
    void begin(PacketSequence s, bool one, std::shared_ptr<const HwGate> gate);
    bool open_link(const std::string& name);
    void close_links();
    void run_for(u32 number, const std::string& link, const std::vector<std::string>& argv);
    void pump();
    void fill();
    void say(char way, const std::string& text);
    void change();
    const Row* here() const;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    PythonAccess& python_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit

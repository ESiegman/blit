#pragma once
// "Watch the CAN bus…", "Open a CAN log…", "Send a CAN frame…" and
// "Replay a CAN log…" (appcan.cpp, appcanreplay.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CanReplay;

class CanFeature {
public:
    CanFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices);
    ~CanFeature();
    void open_log();
    void watch();
    void stop();
    void done();
    bool busy() const;
    void send();
    void sequence();  // the frames as a sequence diagram
    void bits();      // each message's bits shown, those that change lit (again: not)
    void forget();    // which bits have changed, from here on
    void j1939();     // the extended ids read as J1939's, or not
    void replay();  // a log, onto a bus: appcanreplay.cpp
    void replay_pause();
    void replay_step();
    void replay_stop();
    bool key(const SDL_KeyboardEvent& k);

private:
    struct CanUi;
    void dbc_then(std::function<void()> fn);
    void read_then(const std::string& path, u64 most, std::function<void(bool read, const std::string& text)> fn);
    void dbc_use(const std::string& root, std::vector<std::string> found, std::function<void()> fn);
    void use_network(const std::string& name, struct CanNetwork network, const std::function<void()>& fn);
    std::string say(const struct CanFrame& f) const;  // through the database
    void count(struct CanFrame f, std::string* vcd);
    bool begin(const std::string& source);
    void feed(std::string_view text);
    void fill(bool front = false);
    void start(const std::string& iface);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DeviceAccess& devices_;
    std::shared_ptr<CanUi> ui_;
    std::unique_ptr<CanReplay> replay_;
};

}  // namespace blit

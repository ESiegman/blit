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
struct CanNetwork;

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
    struct CanFrames;
    void dbc_then(std::function<void(CanNetwork)> fn);
    void read_then(const std::string& path, u64 most, std::function<void(std::shared_ptr<std::string> text)> fn);
    void dbc_use(const std::string& root, std::vector<std::string> found, std::function<void(CanNetwork)> fn);
    std::shared_ptr<CanFrames> fresh(const std::string& source, CanNetwork network);
    bool watched();  // said that the bus must be let go first
    void count_log(const std::string& path, const std::shared_ptr<std::string>& text, CanNetwork network);
    bool shown();
    std::string say(const struct CanFrame& f) const;  // through the database
    void fill(bool front = false);
    void start(const std::string& iface, CanNetwork network);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DeviceAccess& devices_;
    std::shared_ptr<CanUi> ui_;
    std::unique_ptr<CanReplay> replay_;
};

}  // namespace blit

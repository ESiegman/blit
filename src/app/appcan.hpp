#pragma once
// "Watch the CAN bus…", "Open a CAN log…" and "Send a CAN frame…"
// (appcan.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CanFeature {
public:
    CanFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void open_log();
    void watch();
    void stop();
    void done();
    bool busy() const;
    void send();
    void sequence();  // the frames as a sequence diagram
    bool key(const SDL_KeyboardEvent& k);

private:
    struct CanUi;
    void dbc_then(std::function<void()> fn);
    bool begin(const std::string& source);
    void feed(std::string_view text);
    void fill(bool front = false);
    void start(const std::string& iface);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    std::shared_ptr<CanUi> ui_;
};

}  // namespace blit

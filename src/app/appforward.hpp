#pragma once
// Ports forwarded from the project's machine (appforward.cpp): "Forward a
// port", the ports found listening there or printed in its terminals,
// offered, and the Ports tab: a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct PrintedPort;  // (forward.hpp)

class ForwardFeature {
public:
    ForwardFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void ports_open();
    bool ports_key(const SDL_KeyboardEvent& k);
    void ports_watch();  // (the project's machine's listening ports looked at every few seconds while it is there)
    void ports_printed(const std::string& host, std::vector<PrintedPort> ports);
    void forward_browse(const std::string& host, u16 port, const std::string& url);
    void forward_pick();
    void forward_open(const std::string& host, const std::string& typed);
    void forward_stop_pick();
    void forward_sync();
    bool forward_settled() const;  // (the tests: each -R port listening there, or failed)
    std::string forward_dump();  // (the tests: each port reached, and its connections now)

private:
    struct ForwardUi;
    void ports_fill();
    void ports_unwatch();
    void ports_seen(const std::string& host, std::vector<u16> ports, std::vector<std::string> programs);
    void forward_rows();          // the picker's rows for what is typed
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    std::shared_ptr<ForwardUi> forwardui_;  // (made the first time)
};

}  // namespace blit

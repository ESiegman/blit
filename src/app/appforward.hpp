#pragma once
// Ports forwarded from the project's machine (appforward.cpp): "Forward a
// port", the ports found listening there or printed in its terminals,
// offered, and the Ports tab: a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct PrintedPort;  // (forward.hpp)

class ForwardFeature {
public:
    ForwardFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), session_(session) {}
    void ports_open();
    bool ports_key(const SDL_KeyboardEvent& k);
    void ports_watch();  // (the project's machine's listening ports looked at every few seconds while it is there)
    void ports_printed(const std::string& host, std::vector<PrintedPort> ports);
    void forward_browse(const std::string& host, u16 port, const std::string& url);
    void forward_pick();
    void forward_open(const std::string& host, const std::string& typed);
    void forward_stop_pick();
    // For the session: the ports reached while `folder` was the window's, each
    // the machine and what forward_open takes; and those of a session's reached
    // again (another port here where the one there was is taken).
    std::vector<std::pair<std::string, std::string>> reached(const std::string& folder) const;
    void reach_again(const std::string& folder, const std::vector<std::pair<std::string, std::string>>& ports);
    void forward_sync();
    bool forward_settled() const;  // (the tests: each -R port listening there, or failed)
    std::string forward_dump();  // (the tests: each port reached, and its connections now)

private:
    struct ForwardUi;
    struct Reached {
        std::string said;  // what came of it, for the bottom line ("": said later, once it listens there)
        bool ok = false;
    };
    Reached reach(const std::string& host, const std::string& typed, const std::string& folder, bool any_port);
    void preset_save(const std::string& host, const std::string& spec);  // a name asked for, and written into overrides.conf
    void ports_fill();
    void ports_unwatch();
    void listed(const std::string& name, const std::string& host, const void* port);
    void ports_seen(const std::string& host, std::vector<u16> ports, std::vector<std::string> programs);
    void forward_rows();          // the picker's rows for what is typed
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    SessionAccess& session_;
    std::shared_ptr<ForwardUi> forwardui_;  // (made the first time)
};

}  // namespace blit

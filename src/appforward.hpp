#pragma once
// Ports forwarded from the project's machine (appforward.cpp): "Forward a
// port", the ports found listening there or printed in its terminals,
// offered, and the Ports tab: a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

struct PrintedPort;  // (forward.hpp)

class ForwardFeature {
public:
    explicit ForwardFeature(AppCore& core) : core_(core) {}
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
    void ports_seen(const std::string& host, std::vector<u16> ports, std::vector<std::string> programs);
    void forward_rows();          // the picker's rows for what is typed
    AppCore& core_;
    std::shared_ptr<ForwardUi> forwardui_;  // (made the first time)
};

}  // namespace blit

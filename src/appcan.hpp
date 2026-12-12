#pragma once
// "Watch the CAN bus…", "Open a CAN log…" and "Send a CAN frame…"
// (appcan.cpp): a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include "appcore.hpp"

namespace blit {

class CanFeature {
public:
    explicit CanFeature(AppCore& core) : core_(core) {}
    void open_log();
    void watch();
    void stop();
    void done();
    bool busy() const;
    void send();
    bool key(const SDL_KeyboardEvent& k);

private:
    struct CanUi;
    void dbc_then(std::function<void()> fn);
    bool begin(const std::string& source);
    void feed(std::string_view text);
    void fill(bool front = false);
    void start(const std::string& iface);
    AppCore& core_;
    std::shared_ptr<CanUi> ui_;
};

}  // namespace blit

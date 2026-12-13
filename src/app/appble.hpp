#pragma once
// "Scan for BLE devices…" (appble.cpp): a feature of its own, through
// AppCore.
#include <SDL3/SDL_events.h>

#include "appcore.hpp"

namespace blit {

class BleFeature {
public:
    explicit BleFeature(AppCore& core) : core_(core) {}
    void scan();
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);

private:
    struct BleUi;
    bool helper_ready(std::string* python);
    void connect(const std::string& addr, const std::string& name);
    void fill();
    void command(const std::string& line);
    AppCore& core_;
    std::shared_ptr<BleUi> ui_;
};

}  // namespace blit

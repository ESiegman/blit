#pragma once
// A BLE device let go of: its helper (blehelper.hpp) told to quit and waited
// for on a worker, as it can take a second or two (the radio's own
// disconnecting, or a helper that is stuck and has to be ended). Until then
// the device is not free: it is still claimed, and what wants the radio next
// waits for it. For the BLE tab (appble.cpp) and device updates
// (appdeviceupdate.cpp).
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "blehelper.hpp"
#include "deviceaccess.hpp"
#include "taskrunner.hpp"

namespace blit {

class BleEnding {
public:
    explicit BleEnding(TaskRunner& tasks) : tasks_(tasks) {}
    // (`claim`: what it holds until it has ended.)
    void end(std::unique_ptr<BleHelper> helper, DeviceClaim claim) {
        if (!helper) return;
        claims_.push_back(std::move(claim));
        tasks_.job([this, h = std::shared_ptr<BleHelper>(std::move(helper))](std::stop_token) -> std::function<void()> {
            h->end();
            return [this] { ended(); };
        });
    }
    // `then` once none is ending any more (at once if none is).
    void when_free(std::function<void()> then) {
        if (claims_.empty()) return then();
        waiting_.push_back(std::move(then));
    }
    bool any() const { return !claims_.empty(); }
    const std::vector<DeviceClaim>& claims() const { return claims_; }

private:
    void ended() {
        if (++done_ < claims_.size()) return;
        done_ = 0, claims_.clear();
        for (const std::function<void()>& then : std::exchange(waiting_, {})) then();
    }
    TaskRunner& tasks_;
    std::vector<DeviceClaim> claims_;
    size_t done_ = 0;
    std::vector<std::function<void()>> waiting_;
};

}  // namespace blit

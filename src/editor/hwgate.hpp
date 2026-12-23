#pragma once
// Whether scripts may write to hardware now: until when the user has armed
// it for them (App::hardware_arm). One for the whole program, asked on any
// thread: what works for a script on a thread of its own (hwlink.hpp) asks
// right before each write, so that nothing queued before hardware was
// disarmed, or its time ran out, goes out after.
#include <atomic>

#include "common.hpp"

namespace blit {

class HwGate {
public:
    bool open() const { return until_.load(std::memory_order_acquire) > now_ns(); }
    u64 until() const { return until_.load(std::memory_order_acquire); }  // (now_ns's clock; 0: not armed)
    void arm(u64 until_ns) { until_.store(until_ns, std::memory_order_release); }
    void disarm() { arm(0); }

private:
    std::atomic<u64> until_{0};
};

}  // namespace blit

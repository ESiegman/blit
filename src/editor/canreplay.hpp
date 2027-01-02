#pragma once
// A CAN log sent onto a bus again (appcanreplay.cpp): its frames read, then
// each written when its time comes, on a thread of its own: at the log's
// speed or a multiple of it, as fast as the bus takes them, or one at a
// time. Every frame's time is counted from where the replay began, not from
// the frame before, so that being late once makes nothing after it late.
//
// What the frames go out through is a CanSink: a SocketCAN interface opened
// here (Linux), or python-can in a program of its own for every other
// adapter. Another way to a bus is another sink.
//
// Each frame asks the gate (hwgate.hpp) right before it is written.

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "can.hpp"
#include "common.hpp"
#include "hwgate.hpp"

namespace blit {

struct CanLog {
    std::vector<CanFrame> frames;      // their times from 0, none before the one before it
    std::vector<std::string> buses;    // the interfaces they came on, as they are first met
    u64 unread = 0, errors = 0;        // lines that are not frames; error frames, which are the bus's own to send
    bool timed = false;                // they have times
    double seconds() const { return frames.empty() ? 0 : frames.back().time; }
};
CanLog can_log_read(std::string_view text);

class CanSink {
public:
    virtual ~CanSink() = default;
    // One frame, written before it returns. False: what went wrong in *why.
    virtual bool send(const CanFrame& f, std::string* why) = 0;
};
// The sink for a bus by its name ("can0", "slcan:/dev/ttyACM0"), open (null:
// *why). fd: CAN FD frames are to go through it. `stop` is asked while it
// waits: true ends the wait. `python`: the project's, for a bus that
// python-can speaks to ("": the PATH's python3).
std::unique_ptr<CanSink> can_sink(const std::string& bus, bool fd, const std::function<bool()>& stop, std::string* why, const std::string& python = {});

struct CanPlaySpec {
    std::shared_ptr<const std::vector<CanFrame>> frames;  // (CanLog's: in the order of their times)
    // What opens the bus, on the replay's thread.
    std::function<std::unique_ptr<CanSink>(const std::function<bool()>& stop, std::string* why)> open;
    double speed = 1;     // the log's times over this; 0: no waiting
    bool paused = false;  // begun paused: one frame at a time
    std::shared_ptr<const HwGate> gate;
    std::function<void()> notify;  // something is new (on its thread)
};

class CanPlayer {
public:
    explicit CanPlayer(CanPlaySpec spec);  // (begun)
    ~CanPlayer();                          // stopped, and waited for
    CanPlayer(const CanPlayer&) = delete;
    CanPlayer& operator=(const CanPlayer&) = delete;

    void pause(bool on);
    void step(size_t frames = 1);  // the next ones sent now, and paused after them
    void speed(double x);
    void stop();

    enum State : u8 { kOpening, kPlaying, kPaused, kDone, kStopped, kFailed };
    struct Look {
        State state = kOpening;
        std::string why;  // kFailed
        size_t next = 0;  // the frame that is next (as many are sent)
        double speed = 1;
        // How long after its time a frame was written, over those that had
        // one to keep (not the ones stepped, or sent as fast as they go).
        u64 timed = 0;
        double late_mean = 0, late_most = 0;  // seconds
        bool over() const { return state >= kDone; }
    };
    Look look() const;
    bool news() const;  // notified, and not looked at since

private:
    struct Shared;
    std::unique_ptr<Shared> s_;
};

}  // namespace blit

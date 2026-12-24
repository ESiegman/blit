#pragma once
// The calls an application's logic, run on this machine, makes to the
// hardware layer on a board: carried out one after another, each timed and
// kept (a CallRecording, which its file holds), and answered from such a
// recording where there is no board. CallBroker has the link to the board
// (calllink.hpp) for as long as it lives, and the logic's program comes and
// goes: started again after a change, it finds the board as it was.
//
// A call is too slow by the limit the project gives it. What the link alone
// takes is measured, with the same bytes sent there and back: a call whose
// limit is below that cannot be made in time over this link at all.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "calllink.hpp"
#include "chipviews.hpp"
#include "common.hpp"
#include "hwlayer.hpp"

namespace blit {

struct CallMade {
    u64 at_us = 0;    // from the logic's start
    u32 took_us = 0;
    u32 call = 0;     // its place in the recording's list of functions
    std::string asked, told;  // (hwlayer.hpp's bytes)
    bool apart = false;       // (a replay's: the recording has another call here)
};

// What the link takes by itself: a call with no bytes, and each byte of one.
struct CallCost {
    double base_us = 0, byte_us = 0;
    double of(double bytes) const { return base_us + byte_us * bytes; }
};

struct CallRecording {
    std::string name, link, when;     // the configuration, "ttyACM0, 115200 8N1", "2026-12-23 21:40"
    CallCost cost;
    std::vector<HwFunction> functions;
    std::vector<CallMade> calls;
};
// Its file, a line of JSON for its head and one for each call.
std::string call_recording_head(const CallRecording& r);
std::string call_recording_line(const CallMade& c);
bool call_recording_read(std::string_view text, CallRecording* out, std::string* why);

// A replay: the answers a recording has for the calls as they come. In
// step, the next call is the recording's next; where it is not, the first
// such call is said, and each is answered with what the board gave that
// function for the same arguments, nearest to where the recording is.
class CallReplay {
public:
    explicit CallReplay(std::shared_ptr<const CallRecording> r);
    // False: the recording has no call of that function.
    bool answer(const HwFunction& f, std::string_view asked, CallMade* made);
    size_t made() const { return made_; }
    size_t apart() const { return apart_; }
    size_t left() const { return r_->calls.size() - next_; }
    const std::string& first_apart() const { return first_; }  // "" none

private:
    std::shared_ptr<const CallRecording> r_;
    std::map<std::string, u32, std::less<>> by_text_;  // (a function as it is carried, to its number there)
    size_t next_ = 0, made_ = 0, apart_ = 0;
    std::string first_;
};

// What each function's calls came to.
struct CallTally {
    u64 made = 0, late = 0;
    u64 bytes = 0, total_us = 0;
    u32 worst_us = 0;
    std::vector<u32> last;  // the latest ones' times, at most kCallTallyLast, in no order
    void add(const CallMade& c, double limit_us);
    u32 typical_us() const;
};
inline constexpr size_t kCallTallyLast = 512;

// The times a call may take: a limit for all of them, and some functions' own.
struct CallLimits {
    double all_us = 5000;
    std::map<std::string, double, std::less<>> own_us;
    double of(std::string_view function) const;
};

// ---------------------------------------------------------------- the list

struct CallsShown {
    std::string title;                 // "app on ttyACM0, 115200 8N1"
    std::vector<std::string> notes;    // what is under way, or went wrong
    const std::vector<HwFunction>* functions = nullptr;
    const std::vector<CallTally>* tallies = nullptr;
    CallCost cost;
    bool measured = false;             // (the link's cost is known)
    CallLimits limits;
    const std::vector<CallMade>* calls = nullptr;  // the latest, the last one last
    u64 made = 0;                      // of how many
    i64 only = -1;                     // one function's calls alone
};
// The functions called, each with its times and whether the link is quick
// enough for it, then the calls, the latest first. A row of a function is
// {its number, 0}, a call's {its function's number, 1}.
void calls_text(ChipText* out, const CallsShown& s);
std::string call_time(double us);  // "820 us", "1.42 ms", "2.10 s"

// ---------------------------------------------------------------- the broker

struct CallsSpec {
    HwLayer layer;
    std::string name, link;       // CallRecording's
    std::string folder;           // the run's: `link` (where the socket is) and `last.calls` are written there
    CallLimits limits;
    int answer_ms = 5000;         // how long the board may take over a call
    std::unique_ptr<CallLink> board;              // the link, or:
    std::shared_ptr<const CallRecording> replay;  // a recording in its place
    std::function<void()> notify;                 // something is new (on its thread)
};

class CallBroker {
public:
    explicit CallBroker(CallsSpec spec);
    ~CallBroker();  // (the board let go of, its program left running)
    CallBroker(const CallBroker&) = delete;
    CallBroker& operator=(const CallBroker&) = delete;

    // The logic built again with another hardware layer (the same one: nothing).
    void layer(const HwLayer& l);

    enum State : u8 { kReaching, kReady, kOther, kGone };  // (kOther: the board's program was built with another layer)
    struct Look {
        State state = kReaching;
        std::string why;            // kReaching: what is waited for; kGone: why
        bool running = false;       // a program is connected
        i64 pid = 0;
        u64 runs = 0;               // how many have been
        CallCost cost;
        bool measured = false;
        std::vector<HwFunction> functions;
        std::vector<CallTally> tallies;
        std::vector<CallMade> calls;  // the latest kCallsLooked
        u64 made = 0;
        std::string failed;         // the last call that could not be made ("" none in this run)
        size_t apart = 0, left = 0;  // a replay's
        std::string first_apart;
        std::string unkept;         // why the recording ends early
    };
    Look look() const;
    CallLink* board() const;  // the desk's (null: a replay)

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};
inline constexpr size_t kCallsLooked = 500;
inline constexpr u64 kCallsKept = 1'000'000;  // in a recording

}  // namespace blit

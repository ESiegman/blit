#pragma once
// A way to the small program on a board that makes the logic's hardware
// calls (hostlogic/blit_board.c): bytes asked, and its answer. Two of them:
// its serial port, in frames that a lost or a wrong byte cannot be taken
// for (stuffed, with a CRC, sent again when no answer comes, and never
// carried out twice), and its debug probe, through a mailbox in its memory
// (probemem.hpp). What is asked is the call's number and its arguments;
// each question's own number, by which the board knows one it has answered
// already, is the link's.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "common.hpp"
#include "hwlink.hpp"
#include "probemem.hpp"

namespace blit {

// The device a link holds: opened, let go of for a while, given back.
class CallLink {
public:
    virtual ~CallLink() = default;
    // `body` asked and its answer waited for, at most `ms` (not counting the
    // time the device is lent), on one thread. False, and why.
    virtual bool ask(std::string_view body, std::string* told, std::string* why, int ms, const std::atomic<bool>& stop) = 0;
    // Whether the link was opened since this was last asked: whatever is on
    // the board may be another program.
    virtual bool opened_again() = 0;
    // The asking thread's, while it has nothing to ask: what let_go() waits for is done.
    virtual void rest() = 0;
    // The main thread's (devicedesk.hpp's holder); none of them waits.
    virtual void open() = 0;
    virtual void let_go(std::function<void()> gone) = 0;  // (gone: on another thread; ask() or rest() is to be called after)
    virtual void close(const std::string& why) = 0;
    virtual bool held() const = 0;
};

// Over a serial port (kSerial's spec, its notify the link's own).
std::unique_ptr<CallLink> call_link_serial(HwLinkSpec spec);
// Over a probe: `server` (kProgram's spec, its gate asked before each write;
// where argv is empty none is started) kept running, its memory at `end`.
// Where the mailbox is, is asked each time the board may have been given
// another program, on the asking thread (false, and why: not known).
struct CallProbe {
    HwLinkSpec server;
    std::string kind;
    LoopbackEnd end;
    LoopbackDial dial;
    struct Box {
        u64 at = 0;
        bool big = false;  // the board's words have their high byte first
    };
    std::function<bool(Box*, std::string* why)> box;
};
std::unique_ptr<CallLink> call_link_probe(CallProbe probe);

// A frame of the serial link (blit_board.c says what it is), and the next
// whole and right one's bytes in what came, taken out of it.
std::string call_frame(std::string_view bytes);
bool call_frame_next(std::string* came, std::string* bytes);

}  // namespace blit

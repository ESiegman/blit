#pragma once
// A device a script holds open (blit.hardware, luaapi_hardware.cpp): a serial
// port, an instrument, or a program that talks to a meter or a bus, each on
// a thread of its own, which says when there is something new. Nothing here
// makes the main loop wait. Every write, and every opening (which resets
// some boards), is made only while hardware is armed for scripts, asked
// right before it (hwgate.hpp): what was queued when it is no longer is not
// sent, and said so.
//
// The device can be let go of for a while (a flash needs the port) and
// opened again: what the link has queued waits meanwhile, and whoever reads
// from it notices nothing but the pause. A port that goes away (the board's
// USB resets) is opened again where it comes back.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "hwgate.hpp"
#include "scpi.hpp"
#include "serial.hpp"

namespace blit {

struct HwLinkSpec {
    enum Kind : u8 { kSerial, kInstrument, kProgram } kind = kSerial;
    std::string name;  // what is said of it: "ttyACM0"
    // kSerial
    SerialPortId port;
    SerialConfig config;
    // kInstrument (its timeout: an answer's)
    ScpiAddress address;
    // kProgram: what it prints is what is read; what is sent goes to its stdin (input: it reads one)
    std::vector<std::string> argv;
    bool input = false;
    int timeout_ms = 5000;  // how long the first opening may take
    std::shared_ptr<const HwGate> gate;
    std::function<void()> notify;  // something is new (on its thread)
};

class HwLink {
public:
    // Not opened yet: open(), once the device is free.
    explicit HwLink(HwLinkSpec spec);
    ~HwLink();  // closes it, waiting for nothing
    HwLink(const HwLink&) = delete;
    HwLink& operator=(const HwLink&) = delete;

    void open();  // (again, after let_go: refused, and closed, if hardware is not armed by then)
    // The device let go of until open(): `gone`, on its thread, once it is.
    void let_go(std::function<void()> gone);
    bool settled() const;  // open, or closed for good: not on its way there, nor let go of
    // For good. What `why` says is what those who use it are told.
    void close(const std::string& why = "closed");
    bool closed() const;  // (its thread may have the device a moment longer: held)
    bool held() const;  // the device is open, or about to be: nobody else can have it yet

    enum State : u8 { kOpening, kOpen, kLent, kClosed };
    struct Answer {
        bool ok = false;
        std::string text;  // the answer, or what went wrong
    };
    struct Look {
        State state = kOpening;
        std::string why;      // kClosed: what went wrong, or "closed"
        std::string data;     // what has come since the last look
        std::string refused;  // what was not sent since the last look, and why
        size_t unsent = 0;    // what was asked for and is not done yet (bytes, and other things)
        std::vector<Answer> answers;  // (kInstrument) one for each command, in order
    };
    Look take();
    bool news();  // something new since this last said so

    void send(std::string bytes);              // kSerial, kProgram (with input)
    void lines(int dtr, int rts);              // kSerial: 1 on, 0 off, -1 as it is
    void send_break();                         // kSerial
    void ask(std::string command, bool answered);  // kInstrument (answered: it is a query)

    // Every link's thread ended, or the time up (blit is closing: a meter
    // told to stop powering the board does so first).
    static void settle(int ms);

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};

}  // namespace blit

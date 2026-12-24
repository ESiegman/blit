#pragma once
// A connection to a gdb server (gdbpacket.hpp has its packets): dialed,
// asked and answered, for what reads a board's memory beside its program
// (probemem.hpp) and what stops the program at points (gdbtarget.hpp). One
// thread's.
#include <string>
#include <string_view>

#include "common.hpp"
#include "loopback.hpp"

namespace blit {

class GdbLink {
public:
    GdbLink(LoopbackEnd end, LoopbackDial dial) : end_(std::move(end)), dial_(std::move(dial)) {}
    GdbLink(const GdbLink&) = delete;
    GdbLink& operator=(const GdbLink&) = delete;
    ~GdbLink() { drop(); }
    bool open() const { return conn_.in >= 0; }
    bool dial(std::string* why);
    void drop();
    const LoopbackEnd& end() const { return end_; }

    // As it is, no packet made of it ("\x03" stops the program).
    bool send(std::string_view bytes, std::string* why);
    // The next packet, acknowledged; kNone when `ms` have passed without one.
    enum Got : u8 { kPacket, kNone, kLost };
    Got next(std::string* body, std::string* why, int ms);
    // The same where one has to come: with none, the connection is dropped.
    bool packet(std::string* body, std::string* why, int ms);
    static constexpr int kAnswerMs = 2000;

private:
    LoopbackEnd end_;
    LoopbackDial dial_;
    LoopbackConn conn_;
    std::string came_;
};

// Bytes in hex as a packet has them, and back (false: they are not such).
std::string gdb_hex(std::string_view bytes);
bool gdb_unhex(std::string_view hex, std::string* bytes);

}  // namespace blit

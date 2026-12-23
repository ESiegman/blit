#pragma once
// J1939 over CAN (can.hpp): what an extended frame's id says (its parameter
// group, who sends it, to whom, its priority), the names of the groups the
// protocol itself uses, and a message longer than a frame joined from the
// frames it comes in (the transport protocol of SAE J1939-21: announced to
// all, or asked for and granted to one).

#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "can.hpp"

namespace blit {

inline constexpr u8 kJ1939All = 255;  // the address that is everyone's

struct J1939Id {
    u32 group = 0;  // its parameter group's number (PGN)
    u8 priority = 0, from = 0;
    u8 to = kJ1939All;
};
J1939Id j1939_id(u32 id);
u32 j1939_frame_id(const J1939Id& j);  // back into a frame's id
// "PGN 65262, from 00 to all, priority 6"
std::string j1939_text(const J1939Id& j);
// A group of the protocol's own ("Request", "Address claimed"); "" for any
// other: what those are is for a DBC to say.
std::string_view j1939_name(u32 group);

// The frames of a bus in, the messages of more than one frame out.
class J1939Join {
public:
    // True where f was the last one missing of a message: *out, as a frame of
    // the message's own group with all its bytes (CanFrame::packets says how
    // many frames it came in).
    bool feed(const CanFrame& f, CanFrame* out);
    // How many were begun and never whole: another took their place, the
    // sender gave up, or the next frame did not come in time.
    u64 cut() const { return cut_; }
    size_t open() const { return open_.size(); }  // on their way

private:
    struct Coming {
        u32 group = 0;
        size_t size = 0, left = 0;  // left: packets still to come
        std::string data;
        std::vector<bool> got;
        double last = 0;  // when its last frame came
    };
    std::map<std::tuple<std::string, u8, u8>, Coming> open_;  // (interface, from, to)
    u64 cut_ = 0;
};

}  // namespace blit

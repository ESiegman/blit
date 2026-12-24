#pragma once
// A conversation in a capture (pcapfile.hpp) followed: the packets of one
// TCP connection or one pair of UDP ends, and what each end said, in order.
// TCP's bytes are put together by their sequence numbers: those sent again
// once, those out of order in their place, those missing from the capture
// said as missing.
#include <array>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "pcapfields.hpp"
#include "pcapfile.hpp"

namespace blit {

// The two ends of a TCP or UDP packet, from a to b.
struct PcapEnds {
    u8 protocol = 0;  // 6 TCP, 17 UDP (0: none)
    u8 addr_len = 0;
    std::array<char, 16> a{}, b{};
    u16 aport = 0, bport = 0;
    // 1: the same way, 2: the other way, 0: another conversation.
    int same(const PcapEnds& o) const;
    std::string text(bool second) const;  // "10.0.0.1:80", "[fe80::1]:80"
};
PcapEnds pcap_ends(const PcapLayers& l, std::string_view bytes);

// A conversation's packets: those between its ends, from the first to the
// last (a port used again later is another connection).
struct PcapSpan {
    PcapEnds ends;  // as the packet asked about, or the connection's start, went
    u64 first = 0, last = 0;
};

struct PcapStream {
    PcapSpan span;        // ends.a began it
    struct Piece {
        bool back = false;  // from b to a
        u64 packet = 0;     // the one that brought it, from 0
        i64 ns = 0;
        std::string bytes;
        u64 missing = 0;    // else: so many bytes are not in the capture
    };
    std::vector<Piece> pieces;
    u64 packets = 0;
    u64 there = 0, back = 0;   // bytes each way
    u64 again = 0;             // bytes sent more than once
    bool more = false;         // (more than `most`: the rest left out)
};

// The conversation of a packet (from 0), up to `most` bytes of it. False,
// and why, when it is no TCP or UDP packet; stopped, with why empty.
bool pcap_follow(const PcapFile& f, u64 packet, u64 most, std::stop_token stop, PcapStream* out, std::string* why);

// Its text to read: each turn under a line that says who, from which packet
// and when, its bytes as text (or, with hex, as rows of a hex dump).
struct PcapStreamText {
    std::string text;
    std::vector<u32> off;     // runs of a style, from off[i] on:
    std::vector<u8> style;    // 0 a's, 3 b's, 4 blit's own words
    std::vector<u64> packet;  // each line's packet (~0: none)
};
PcapStreamText pcap_stream_text(const PcapStream& s, bool hex, i64 start);
bool pcap_stream_binary(const PcapStream& s);  // more to be read in hex than as text

std::string pcap_seconds(i64 ns, bool fine = false);  // "0.001234" (fine: to the nanosecond)

}  // namespace blit

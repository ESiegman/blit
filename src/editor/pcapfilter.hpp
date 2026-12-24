#pragma once
// The filter typed in a capture's tab (pcaptabs.hpp): tests of the packets'
// fields (pcapfields.hpp has their names), joined and grouped, in the way
// Wireshark's display filters are written:
//
//     tcp.port == 443 && ip.addr == 10.0.0.0/8
//     udp and not (port == 53 or port == 5353)
//     tcp.flags.syn && !tcp.flags.ack
//     frame.len > 1000        data contains "HTTP"      data contains 0d:0a
//     stream == 12            the conversation packet 12 is of
//     checksum.wrong          10.0.0.1                  "login"
//
// A name alone asks whether a packet has it (a flag: whether it is set). An
// address alone is any address of the packet, quoted text alone is looked
// for in all of it. != is "has it, and none of them is".
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "pcapfields.hpp"
#include "pcapfile.hpp"
#include "pcapstream.hpp"

namespace blit {

class PcapFilter {
public:
    // What was typed, read. Null, and why, when it is no filter.
    static std::shared_ptr<PcapFilter> read(std::string_view typed, std::string* why);

    // The packets its `stream ==` tests name, looked up (on a worker: a file
    // may have to be gone through). False, and why: one is no TCP or UDP
    // packet; stopped, with why empty.
    bool ready(const PcapFile& file, std::stop_token stop, std::string* why);
    bool follows() const;  // whether it has one: the file is then to be read to its end first
    // Whether it asks for checksums, which only then are worked out.
    bool checks() const { return checks_; }
    // Packets outside [first, last] cannot pass (a stream alone).
    u64 first() const { return first_; }
    u64 last() const { return last_; }

    // `start`: the capture's first time, for frame.time_relative.
    bool pass(u64 number, const PcapPacket& p, const PcapLayers& l, i64 start) const;

private:
    friend struct PcapFilterReader;
    enum Op : u8 { kAnd, kOr, kNot, kHas, kSet, kEq, kNe, kLt, kLe, kGt, kGe, kContains };
    enum Of : u8 { kFields, kNumber, kLen, kCaptured, kTime, kAll, kAnyAddress, kStream, kInterface };
    struct Node {
        Op op = kHas;
        Of of = kFields;
        std::vector<u16> rows;      // kFields: any of these
        int a = -1, b = -1;         // kAnd, kOr, kNot
        u64 num = 0;                // the value, as a number
        double real = 0;            // (kTime: seconds)
        std::string bytes;          // as bytes: an address, or what to look for
        u8 prefix = 0;              // an address's leading bits that count
        PcapSpan stream;            // kStream
    };
    bool test(int node, u64 number, const PcapPacket& p, const PcapLayers& l, i64 start) const;
    std::vector<Node> nodes_;
    int root_ = -1;
    bool checks_ = false;
    u64 first_ = 0, last_ = ~0ull;
};

// The names a filter knows that are no field's, each with what it is.
struct PcapPseudo {
    const char* id;
    const char* what;
};
const std::vector<PcapPseudo>& pcap_pseudo_fields();

}  // namespace blit

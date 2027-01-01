#pragma once
// The filter typed in a capture's tab (pcaptabs.hpp), in the language of
// every filter (fieldfilter.hpp): its fields are the packets'
// (pcapfields.hpp has their names), as Wireshark's display filters have them:
//
//     tcp.port == 443 && ip.addr == 10.0.0.0/8
//     udp and not (port == 53 or port == 5353)
//     tcp.flags.syn && !tcp.flags.ack
//     frame.len > 1000        data contains "HTTP"      data contains 0d:0a
//     stream == 12            the conversation packet 12 is of
//     checksum.wrong          10.0.0.1                  "login"
//
// Here a field's name alone asks whether a packet has it (a flag: whether it
// is set), and an address alone is any address of the packet. Other text
// alone is looked for in all of it. A field a packet has more than once
// passes if any of them does; != is what == is not.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "fieldfilter.hpp"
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
    friend class PcapNames;
    enum Of : u8 { kFields, kNumber, kLen, kCaptured, kTime, kAll, kAnyAddress, kStream, kInterface };
    // What a test (its `field` is one of these) asks of a packet.
    struct Asked {
        Of of = kFields;
        std::vector<u16> rows;      // kFields: any of these
        u64 num = 0;                // the value, as a number
        double real = 0;            // (kTime: seconds)
        std::string bytes;          // as bytes: an address, or what to look for as it is
        u8 prefix = 0;              // an address's leading bits that count
        PcapSpan stream;            // kStream
    };
    bool holds(const FilterTest& t, u64 number, const PcapPacket& p, const PcapLayers& l, i64 start) const;
    FieldFilter filter_;
    std::vector<Asked> asked_;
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

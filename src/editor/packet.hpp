#pragma once
// Packets built from named fields (apppackets.cpp): .blit/packets.json says
// the links there are (a serial port, a CAN bus, an SPI device), each
// packet's layout (the serial decoders' own, embcheck.hpp: start bytes,
// typed fields, a length, a CRC), and sequences of packets sent with the
// reply each is to bring and what that has to say. Here: that file read, a
// packet's bytes made from its fields' values, a packet read back out of
// bytes, and a value checked. Runs nothing (packetrun.hpp does).
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "embcheck.hpp"

namespace blit {

// Where packets go. A kind of link is a row of packetlink.cpp's table.
struct PacketLink {
    std::string name;
    enum Kind : u8 { kSerial, kCan, kSpi } kind = kSerial;
    std::string at;       // "/dev/ttyACM0", or "board": the run configuration's; "can0", "slcan:/dev/ttyACM1"; "/dev/spidev0.0", "ftdi://ftdi:232h/1"
    std::vector<std::string> command;  // (kSpi: a program of one's own instead, given the bytes in hex)
    std::string framing;  // kSerial: "115200 8N1" ("": the settings' speed)
    u32 hz = 0;           // kSpi: the clock; kCan: the bit rate, for an adapter that has to be told
    int mode = 0;         // kSpi: 0 to 3
    int cs = 0;           // kSpi: which chip select, of an adapter with several
    u8 fill = 0;          // kSpi: what is sent while only reading
};

struct PacketField {
    FrameField frame;
    std::string value;    // what it is unless something else is said ("" 0, or nothing)
    bool fixed = false;   // ("is": it is always that, which is also how the packet is known when it comes)
    std::vector<std::pair<std::string, i64>> names;  // its values' names ("READ": 1)
};

struct PacketSpec {
    std::string name, link;  // (link "": it is only read, in captures, where `port` carries it)
    u16 port = 0;         // the UDP or TCP port it goes to or comes from (0: none is said)
    FrameSpec frame;      // (its fields: the same, in the same order)
    std::vector<PacketField> fields;
    u32 id = 0;           // (on CAN)
    bool extended = false;
    const PacketField* field(std::string_view name) const;
    // Its length where that never changes (0: it does).
    size_t fixed_size() const;
};

// Values given to fields, or kept from replies: a field's (or a kept
// value's) name, and the value as it is written.
using PacketValues = std::map<std::string, std::string, std::less<>>;

struct PacketStep {
    std::string send;     // the packet sent ("": none)
    PacketValues with;
    std::string expect;   // the packet that is to come ("": none)
    std::vector<std::pair<std::string, std::vector<std::string>>> where;  // a field, and what it may be: any of these
    std::vector<std::pair<std::string, std::string>> keep;  // a field's value kept as a name ($NAME after)
    int timeout_ms = 1000, retries = 0, wait_ms = 0;
    bool overlap = false;  // SPI: the reply comes in the same clocks as what is sent, not after them
};

struct PacketSequence {
    std::string name;
    int times = 1;
    std::vector<PacketStep> steps;
};

struct PacketBook {
    std::vector<PacketLink> links;
    std::vector<PacketSpec> packets;
    std::vector<PacketSequence> sequences;
    const PacketLink* link(std::string_view name) const;
    const PacketSpec* packet(std::string_view name) const;
    const PacketSequence* sequence(std::string_view name) const;
};
// .blit/packets.json read; what is wrong with it in errors, a line each (the
// packets and sequences without a mistake are there all the same).
PacketBook packet_book_read(std::string_view json, std::vector<std::string>* errors);
// One to begin with.
std::string packet_book_example();

// A packet's bytes, its length and CRC worked out: `with`'s values over its
// own, `kept`'s for $NAME in them. A number is worked out as an expression
// ("0x80 | 3", "READ | TEMP" with the field's names, "$seq + 1"), text has
// the macros' escapes, bytes are hex. False, and why: a value too large for
// its field, one that is no field's.
bool packet_build(const PacketSpec& p, const PacketValues& with, const PacketValues& kept, std::string* out, std::string* why);

// A packet's fields out of its bytes. False, and why, when these are not
// one: too short, other start bytes, a wrong CRC, a fixed field otherwise.
struct PacketRead {
    struct Field {
        std::string name, text;  // (text: as shown: "21.5", "READ", "AA 01")
        std::string raw;         // its value to work with: a whole number, as it is in the packet, or scaled, or as text
        u32 at = 0, size = 0;    // its bytes in the packet
    };
    std::vector<Field> fields;
    bool crc_wrong = false;      // (that is all that is wrong)
    const Field* field(std::string_view name) const;
    std::string words() const;   // "cmd=READ temp=21.5"
};
bool packet_read(const PacketSpec& p, std::string_view bytes, PacketRead* out, std::string* why);

// Whether a value read is what a step wants: "5", "READ", "!= 0", ">= 20",
// "20..30", "$seq". False with why "" when it is not; with why when `want`
// cannot be worked out.
bool packet_check(const PacketField& f, const PacketRead::Field& got, std::string_view want, const PacketValues& kept, std::string* why);

std::string packet_hex(std::string_view bytes);  // "AA 55 01"
std::string packet_type(const FrameField& f);    // "u16be", "bytes 4"

}  // namespace blit

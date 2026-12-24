#pragma once
// What is inside a captured packet (pcapfile.hpp): its headers, from the
// link's to TCP's and UDP's, as fields, each with its place among the bytes.
// Every use of them goes through these: the tree and the lit bytes, the
// table's columns, the filter (pcapfilter.hpp), a stream followed
// (pcapstream.hpp).
//
// To add a field: a row of the table in pcapfields.cpp (its name in a filter,
// its label, what kind of value it is) and a line in its protocol's reader.
// To add a protocol: a reader, and a row in the table of what carries it
// (links, Ethernet types, IP protocols). Fields are numbers and places, not
// text: reading a packet allocates nothing once the list has grown, so a
// filter can read every packet of a large file.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class PcapKind : u8 {
    kHead,   // a protocol's header, or a part of one: a row that opens
    kDec, kHex,
    kFlag,   // a bit
    kMac, kIp4, kIp6,
    kBytes,  // shown in hex
    kSays,   // its label says it all
};

struct PcapFieldDef {
    const char* id;     // its name in a filter ("tcp.srcport")
    const char* label;  // "Source port"
    PcapKind kind;
    const char* (*names)(u64 v);  // a value's name ("https"), or null
    const char* unit;             // after its value ("s"), or null
};

struct PcapField {
    u16 def = 0;      // its row (pcap_field_defs())
    u8 depth = 0;
    enum Verdict : u8 { kNone, kRight, kWrong } verdict = kNone;  // (a checksum's, where they are worked out)
    u32 at = 0, len = 0;  // its bytes in the packet
    u64 num = 0;          // its value (not kIp6's, kBytes')
};

// A packet read.
struct PcapLayers {
    std::vector<PcapField> fields;  // (as they are in it, a header's own after it, one deeper)
    u16 inner = 0;                  // the innermost protocol's header: its row
    // The innermost addresses: where they are (addr_len 0: none; 4, 6 a MAC's, 16).
    u32 src = 0, dst = 0;
    u8 addr_len = 0;
    u8 carries = 0;                 // the IP protocol the innermost IP header carries (0: none, or not its first fragment)
    u8 transport = 0;               // 6 TCP, 17 UDP, with these two ports
    u16 sport = 0, dport = 0;
    u32 seq = 0, ack = 0;
    u8 tcp_flags = 0;
    // What the innermost protocol carries: its bytes here, and how many there were on the wire.
    u32 payload = 0, payload_len = 0, payload_whole = 0;
    bool cut = false;     // its headers do not all fit in what was captured, or are damaged
};

constexpr u8 kTcpFin = 1, kTcpSyn = 2, kTcpRst = 4, kTcpPsh = 8, kTcpAck = 16;

// (checks: the checksums worked out too.)
void pcap_dissect(u32 link, std::string_view bytes, u32 wire_len, bool checks, PcapLayers* out);

std::span<const PcapFieldDef> pcap_field_defs();
// A name in a filter to the rows it means: its own, or several ("ip.addr":
// source and destination). Empty: there is none.
std::vector<u16> pcap_fields_named(std::string_view id);
// Rows whose name is the closest to one that is none ("" when nothing is near).
std::string pcap_field_like(std::string_view id);
u16 pcap_checksum_wrong();  // the row that says a checksum is wrong

// As the tree says it ("Source port: 443 (https)"), and its value alone.
std::string pcap_field_text(const PcapField& f, const PcapLayers& l, std::string_view bytes);
std::string pcap_field_value(const PcapField& f, std::string_view bytes);
// The filter that asks for its value ("tcp.srcport == 443").
std::string pcap_field_filter(const PcapField& f, std::string_view bytes);

// The table's columns.
std::string pcap_protocol(const PcapLayers& l);                          // "TCP"
std::string pcap_address(std::string_view bytes, u32 at, u8 len);        // "10.0.0.1"
std::string pcap_info(const PcapLayers& l, std::string_view bytes);      // "51514 → 443 (https) [SYN]"
const char* pcap_port_name(u64 port);                                    // "https" ("": none of the well-known)

}  // namespace blit

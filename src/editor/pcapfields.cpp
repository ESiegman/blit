// A captured packet's headers read as fields, and said in words (pcapfields.hpp).
#include "pcapfields.hpp"

#include <arpa/inet.h>

#include <algorithm>
#include <cstring>
#include <iterator>

#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

// ---- names of values

struct Named {
    u32 value;
    const char* name;
};
template <size_t N>
const char* named(const Named (&table)[N], u64 v) {
    for (const Named& n : table)
        if (n.value == v) return n.name;
    return "";
}

constexpr Named kPorts[] = {
    {20, "ftp-data"}, {21, "ftp"}, {22, "ssh"}, {23, "telnet"}, {25, "smtp"}, {53, "dns"}, {67, "dhcp server"}, {68, "dhcp client"}, {69, "tftp"}, {80, "http"},
    {88, "kerberos"}, {110, "pop3"}, {123, "ntp"}, {137, "netbios-ns"}, {138, "netbios-dgm"}, {139, "netbios-ssn"}, {143, "imap"}, {161, "snmp"}, {162, "snmp trap"},
    {179, "bgp"}, {319, "ptp event"}, {320, "ptp general"}, {389, "ldap"}, {443, "https"}, {445, "smb"}, {465, "smtps"}, {500, "isakmp"}, {502, "modbus"}, {514, "syslog"},
    {546, "dhcpv6 client"}, {547, "dhcpv6 server"}, {554, "rtsp"}, {587, "submission"}, {623, "ipmi"}, {631, "ipp"}, {636, "ldaps"}, {853, "dns over tls"}, {993, "imaps"},
    {995, "pop3s"}, {1337, "smp"}, {1433, "ms-sql"}, {1534, "tcf"}, {1812, "radius"}, {1883, "mqtt"}, {1900, "ssdp"}, {2049, "nfs"}, {2222, "ethernet/ip"}, {2375, "docker"},
    {2542, "hw_server xvc"}, {3121, "hw_server"}, {3240, "usbip"}, {3306, "mysql"}, {3333, "openocd gdb"}, {3389, "rdp"}, {4789, "vxlan"}, {5060, "sip"}, {5201, "iperf3"},
    {5353, "mdns"}, {5355, "llmnr"}, {5432, "postgresql"}, {5683, "coap"}, {5684, "coaps"}, {5900, "vnc"}, {6379, "redis"}, {8080, "http-alt"}, {8443, "https-alt"},
    {8883, "mqtts"}, {13400, "doip"}, {30490, "some/ip sd"}, {44818, "ethernet/ip"}, {47808, "bacnet"}, {51820, "wireguard"},
};
const char* ether_type_name(u64 v);
const char* ip_protocol_name(u64 v);
const char* arp_op_name(u64 v) {
    static constexpr Named k[] = {{1, "request"}, {2, "reply"}, {3, "reverse request"}, {4, "reverse reply"}};
    return named(k, v);
}
const char* icmp_type_name(u64 v) {
    static constexpr Named k[] = {{0, "echo reply"}, {3, "destination unreachable"}, {4, "source quench"}, {5, "redirect"}, {8, "echo request"}, {9, "router advertisement"},
                                  {10, "router solicitation"}, {11, "time exceeded"}, {12, "parameter problem"}, {13, "timestamp request"}, {14, "timestamp reply"}};
    return named(k, v);
}
const char* icmp6_type_name(u64 v) {
    static constexpr Named k[] = {{1, "destination unreachable"}, {2, "packet too big"}, {3, "time exceeded"}, {4, "parameter problem"}, {128, "echo request"}, {129, "echo reply"},
                                  {130, "listener query"}, {131, "listener report"}, {132, "listener done"}, {133, "router solicitation"}, {134, "router advertisement"},
                                  {135, "neighbour solicitation"}, {136, "neighbour advertisement"}, {137, "redirect"}, {143, "listener report v2"}};
    return named(k, v);
}
const char* tcp_option_name(u64 v) {
    static constexpr Named k[] = {{0, "end"}, {1, "padding"}, {2, "largest segment"}, {3, "window scale"}, {4, "selective acks allowed"}, {5, "selective acks"},
                                  {8, "timestamps"}, {28, "user timeout"}, {29, "authentication"}, {30, "multipath"}, {34, "fast open"}};
    return named(k, v);
}
const char* sll_type_name(u64 v) {
    static constexpr Named k[] = {{0, "to this machine"}, {1, "broadcast"}, {2, "multicast"}, {3, "to another machine"}, {4, "sent by this machine"}};
    return named(k, v);
}

// ---- the fields

enum Row : u16 {
    kEth, kEthDst, kEthSrc, kEthType, kEthLen, kEthTail,
    kLlc, kLlcDsap, kLlcSsap, kLlcControl, kLlcOui, kLlcType,
    kVlan, kVlanPriority, kVlanDrop, kVlanId, kVlanType,
    kSll, kSllPacket, kSllLink, kSllAddress, kSllProtocol, kSllInterface,
    kLoop, kLoopFamily,
    kArp, kArpHardware, kArpProtocol, kArpOp, kArpSrcMac, kArpSrcIp, kArpDstMac, kArpDstIp,
    kIp, kIpVersion, kIpHeader, kIpDscp, kIpEcn, kIpLen, kIpId, kIpDont, kIpMore, kIpOffset, kIpTtl, kIpProto, kIpSum, kIpSrc, kIpDst, kIpOptions,
    kIp6, kIp6Version, kIp6Class, kIp6Flow, kIp6Len, kIp6Next, kIp6Hops, kIp6Src, kIp6Dst, kIp6Extension, kIp6Offset, kIp6More, kIp6Id,
    kIcmp, kIcmpType, kIcmpCode, kIcmpSum, kIcmpId, kIcmpSeq, kIcmpTarget,
    kIcmp6, kIcmp6Type, kIcmp6Code, kIcmp6Sum, kIcmp6Id, kIcmp6Seq, kIcmp6Target,
    kTcp, kTcpSrc, kTcpDst, kTcpSeq, kTcpAckNo, kTcpHeader, kTcpFlags, kTcpF0, kTcpF1, kTcpF2, kTcpF3, kTcpF4, kTcpF5, kTcpF6, kTcpF7, kTcpF8, kTcpWindow, kTcpSum, kTcpUrgent,
    kTcpOption, kTcpMss, kTcpScale, kTcpTsVal, kTcpTsEcho, kTcpLen,
    kUdp, kUdpSrc, kUdpDst, kUdpLen, kUdpSum,
    kCan, kCanId, kCanExtended, kCanRemote, kCanError, kCanLen, kCanFd,
    kData, kSumWrong, kFragment, kCut, kNotAll, kUnknown,
    kRows,
};

constexpr PcapFieldDef kDefs[] = {
    {"eth", "Ethernet", PcapKind::kHead, nullptr, nullptr},
    {"eth.dst", "Destination", PcapKind::kMac, nullptr, nullptr},
    {"eth.src", "Source", PcapKind::kMac, nullptr, nullptr},
    {"eth.type", "Type", PcapKind::kHex, ether_type_name, nullptr},
    {"eth.len", "Length", PcapKind::kDec, nullptr, nullptr},
    {"eth.trailer", "Padding or trailer", PcapKind::kBytes, nullptr, nullptr},
    {"llc", "Logical link control", PcapKind::kHead, nullptr, nullptr},
    {"llc.dsap", "Destination service", PcapKind::kHex, nullptr, nullptr},
    {"llc.ssap", "Source service", PcapKind::kHex, nullptr, nullptr},
    {"llc.control", "Control", PcapKind::kHex, nullptr, nullptr},
    {"llc.oui", "Organization", PcapKind::kHex, nullptr, nullptr},
    {"llc.type", "Type", PcapKind::kHex, ether_type_name, nullptr},
    {"vlan", "VLAN tag", PcapKind::kHead, nullptr, nullptr},
    {"vlan.priority", "Priority", PcapKind::kDec, nullptr, nullptr},
    {"vlan.dei", "Dropped first", PcapKind::kFlag, nullptr, nullptr},
    {"vlan.id", "VLAN", PcapKind::kDec, nullptr, nullptr},
    {"vlan.type", "Type", PcapKind::kHex, ether_type_name, nullptr},
    {"sll", "Linux cooked capture", PcapKind::kHead, nullptr, nullptr},
    {"sll.pkttype", "Packet", PcapKind::kDec, sll_type_name, nullptr},
    {"sll.hatype", "Kind of link", PcapKind::kDec, nullptr, nullptr},
    {"sll.src", "Link address", PcapKind::kBytes, nullptr, nullptr},
    {"sll.type", "Type", PcapKind::kHex, ether_type_name, nullptr},
    {"sll.ifindex", "Interface number", PcapKind::kDec, nullptr, nullptr},
    {"null", "Loopback", PcapKind::kHead, nullptr, nullptr},
    {"null.family", "Family", PcapKind::kDec, nullptr, nullptr},
    {"arp", "Address resolution", PcapKind::kHead, nullptr, nullptr},
    {"arp.hw.type", "Hardware", PcapKind::kDec, nullptr, nullptr},
    {"arp.proto.type", "Protocol", PcapKind::kHex, ether_type_name, nullptr},
    {"arp.opcode", "Operation", PcapKind::kDec, arp_op_name, nullptr},
    {"arp.src.hw", "Sender's hardware address", PcapKind::kMac, nullptr, nullptr},
    {"arp.src.ip", "Sender's IP address", PcapKind::kIp4, nullptr, nullptr},
    {"arp.dst.hw", "Target's hardware address", PcapKind::kMac, nullptr, nullptr},
    {"arp.dst.ip", "Target's IP address", PcapKind::kIp4, nullptr, nullptr},
    {"ip", "Internet Protocol v4", PcapKind::kHead, nullptr, nullptr},
    {"ip.version", "Version", PcapKind::kDec, nullptr, nullptr},
    {"ip.hdr_len", "Header length", PcapKind::kDec, nullptr, "bytes"},
    {"ip.dscp", "Service class (DSCP)", PcapKind::kDec, nullptr, nullptr},
    {"ip.ecn", "Congestion bits (ECN)", PcapKind::kDec, nullptr, nullptr},
    {"ip.len", "Total length", PcapKind::kDec, nullptr, "bytes"},
    {"ip.id", "Identification", PcapKind::kHex, nullptr, nullptr},
    {"ip.flags.df", "Don't fragment", PcapKind::kFlag, nullptr, nullptr},
    {"ip.flags.mf", "More fragments", PcapKind::kFlag, nullptr, nullptr},
    {"ip.frag_offset", "Fragment offset", PcapKind::kDec, nullptr, "bytes"},
    {"ip.ttl", "Time to live", PcapKind::kDec, nullptr, nullptr},
    {"ip.proto", "Protocol", PcapKind::kDec, ip_protocol_name, nullptr},
    {"ip.checksum", "Header checksum", PcapKind::kHex, nullptr, nullptr},
    {"ip.src", "Source", PcapKind::kIp4, nullptr, nullptr},
    {"ip.dst", "Destination", PcapKind::kIp4, nullptr, nullptr},
    {"ip.options", "Options", PcapKind::kBytes, nullptr, nullptr},
    {"ipv6", "Internet Protocol v6", PcapKind::kHead, nullptr, nullptr},
    {"ipv6.version", "Version", PcapKind::kDec, nullptr, nullptr},
    {"ipv6.tclass", "Traffic class", PcapKind::kHex, nullptr, nullptr},
    {"ipv6.flow", "Flow label", PcapKind::kHex, nullptr, nullptr},
    {"ipv6.plen", "Payload length", PcapKind::kDec, nullptr, "bytes"},
    {"ipv6.nxt", "Next header", PcapKind::kDec, ip_protocol_name, nullptr},
    {"ipv6.hlim", "Hop limit", PcapKind::kDec, nullptr, nullptr},
    {"ipv6.src", "Source", PcapKind::kIp6, nullptr, nullptr},
    {"ipv6.dst", "Destination", PcapKind::kIp6, nullptr, nullptr},
    {"ipv6.ext", "Extension header", PcapKind::kDec, ip_protocol_name, nullptr},
    {"ipv6.frag.offset", "Fragment offset", PcapKind::kDec, nullptr, "bytes"},
    {"ipv6.frag.more", "More fragments", PcapKind::kFlag, nullptr, nullptr},
    {"ipv6.frag.id", "Identification", PcapKind::kHex, nullptr, nullptr},
    {"icmp", "Internet Control Message Protocol", PcapKind::kHead, nullptr, nullptr},
    {"icmp.type", "Type", PcapKind::kDec, icmp_type_name, nullptr},
    {"icmp.code", "Code", PcapKind::kDec, nullptr, nullptr},
    {"icmp.checksum", "Checksum", PcapKind::kHex, nullptr, nullptr},
    {"icmp.ident", "Identifier", PcapKind::kDec, nullptr, nullptr},
    {"icmp.seq", "Sequence number", PcapKind::kDec, nullptr, nullptr},
    {"icmp.gateway", "Gateway", PcapKind::kIp4, nullptr, nullptr},
    {"icmpv6", "Internet Control Message Protocol v6", PcapKind::kHead, nullptr, nullptr},
    {"icmpv6.type", "Type", PcapKind::kDec, icmp6_type_name, nullptr},
    {"icmpv6.code", "Code", PcapKind::kDec, nullptr, nullptr},
    {"icmpv6.checksum", "Checksum", PcapKind::kHex, nullptr, nullptr},
    {"icmpv6.ident", "Identifier", PcapKind::kDec, nullptr, nullptr},
    {"icmpv6.seq", "Sequence number", PcapKind::kDec, nullptr, nullptr},
    {"icmpv6.target", "Target", PcapKind::kIp6, nullptr, nullptr},
    {"tcp", "Transmission Control Protocol", PcapKind::kHead, nullptr, nullptr},
    {"tcp.srcport", "Source port", PcapKind::kDec, pcap_port_name, nullptr},
    {"tcp.dstport", "Destination port", PcapKind::kDec, pcap_port_name, nullptr},
    {"tcp.seq", "Sequence number", PcapKind::kDec, nullptr, nullptr},
    {"tcp.ack", "Acknowledged up to", PcapKind::kDec, nullptr, nullptr},
    {"tcp.hdr_len", "Header length", PcapKind::kDec, nullptr, "bytes"},
    {"tcp.flags", "Flags", PcapKind::kHex, nullptr, nullptr},
    {"tcp.flags.fin", "Finished (FIN)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.syn", "Start (SYN)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.reset", "Reset (RST)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.push", "Push (PSH)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.ack", "Acknowledges (ACK)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.urg", "Urgent (URG)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.ece", "Congestion seen (ECE)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.cwr", "Window made smaller (CWR)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.flags.ns", "Nonce (NS)", PcapKind::kFlag, nullptr, nullptr},
    {"tcp.window", "Window", PcapKind::kDec, nullptr, nullptr},
    {"tcp.checksum", "Checksum", PcapKind::kHex, nullptr, nullptr},
    {"tcp.urgent", "Urgent pointer", PcapKind::kDec, nullptr, nullptr},
    {"tcp.option", "Option", PcapKind::kDec, tcp_option_name, nullptr},
    {"tcp.option.mss", "Largest segment", PcapKind::kDec, nullptr, "bytes"},
    {"tcp.option.wscale", "Window scale: times 2 to the", PcapKind::kDec, nullptr, nullptr},
    {"tcp.option.tsval", "Timestamp", PcapKind::kDec, nullptr, nullptr},
    {"tcp.option.tsecr", "Timestamp answered", PcapKind::kDec, nullptr, nullptr},
    {"tcp.len", "Data length", PcapKind::kDec, nullptr, "bytes"},
    {"udp", "User Datagram Protocol", PcapKind::kHead, nullptr, nullptr},
    {"udp.srcport", "Source port", PcapKind::kDec, pcap_port_name, nullptr},
    {"udp.dstport", "Destination port", PcapKind::kDec, pcap_port_name, nullptr},
    {"udp.length", "Length", PcapKind::kDec, nullptr, "bytes"},
    {"udp.checksum", "Checksum", PcapKind::kHex, nullptr, nullptr},
    {"can", "CAN frame", PcapKind::kHead, nullptr, nullptr},
    {"can.id", "Identifier", PcapKind::kHex, nullptr, nullptr},
    {"can.extended", "Extended identifier", PcapKind::kFlag, nullptr, nullptr},
    {"can.remote", "Remote request", PcapKind::kFlag, nullptr, nullptr},
    {"can.error", "Error message", PcapKind::kFlag, nullptr, nullptr},
    {"can.len", "Data length", PcapKind::kDec, nullptr, "bytes"},
    {"can.fd", "CAN FD", PcapKind::kFlag, nullptr, nullptr},
    {"data", "Data", PcapKind::kBytes, nullptr, nullptr},
    {"checksum.wrong", "Not what its bytes come to", PcapKind::kHex, nullptr, nullptr},
    {"fragment", "A later part of a packet sent in fragments: its data is the middle of something", PcapKind::kSays, nullptr, nullptr},
    {"cut", "Its bytes end inside this header", PcapKind::kSays, nullptr, nullptr},
    {"not_all", "The rest was not captured", PcapKind::kSays, nullptr, nullptr},
    {"unknown", "Not a header blit reads", PcapKind::kSays, nullptr, nullptr},
};
static_assert(std::size(kDefs) == kRows);

// ---- reading

struct Reader {
    std::string_view b;
    PcapLayers& out;
    bool checks;
    u32 whole;  // where the packet ended on the wire (b may be shorter)
    int nested = 0;
    bool partial = false;  // the first of several fragments, or a packet quoted: its checksum covers more than is here
    bool quoting = false;

    u32 held() const { return static_cast<u32>(b.size()); }
    bool has(u32 at, u32 n) const { return at <= b.size() && n <= b.size() - at; }
    u8 u8_(u32 at) const { return at < b.size() ? static_cast<u8>(b[at]) : 0; }  // (past what was captured: 0, and add() leaves the field out)
    u16 u16_(u32 at) const { return static_cast<u16>(u8_(at) << 8 | u8_(at + 1)); }
    u32 u32_(u32 at) const { return static_cast<u32>(u16_(at)) << 16 | u16_(at + 2); }
    u64 mac(u32 at) const { return static_cast<u64>(u16_(at)) << 32 | u32_(at + 2); }

    PcapField none{};
    PcapField& add(Row row, u8 depth, u32 at, u32 len, u64 num = 0) {
        if (!has(at, len)) return none;
        return out.fields.emplace_back(PcapField{row, depth, PcapField::kNone, at, len, num});
    }
    void head(Row row, u32 at, u32 len) {
        add(row, 0, std::min(at, held()), len);
        out.inner = row;
    }
    // A header of n bytes at `at`, if they are all there; else what is of it.
    bool header(Row row, u32 at, u32 n) {
        const bool all = has(at, n);
        head(row, at, all ? n : held() - std::min(at, held()));
        if (!all) add(whole > held() ? kNotAll : kCut, 1, std::min(at, held()), 0), out.cut = true;
        return all;
    }
    // The same, for one whose first bytes say much by themselves (ports, a
    // type): read as far as it was captured.
    bool begins(Row row, u32 at, u32 n) { return header(row, at, n) || at < held(); }
    void addresses(u32 src, u32 dst, u8 len) { out.src = src, out.dst = dst, out.addr_len = len; }
    // What is carried from `at` to the packet's end.
    void data(u32 at) {
        at = std::min(at, whole);
        out.payload = std::min(at, held());
        out.payload_len = std::min(held(), whole) - out.payload;
        out.payload_whole = whole - at;
    }
    void rest(u32 at) {
        data(at);
        if (out.payload_len) add(kData, 0, out.payload, out.payload_len);
        if (out.payload_whole > out.payload_len) add(kNotAll, 0, held(), 0);
    }

    // The Internet checksum, over [at, end), begun from `sum`.
    u64 sum(u32 at, u32 end, u64 s = 0) const {
        for (; at + 1 < end; at += 2) s += u16_(at);
        if (at < end) s += static_cast<u32>(u8_(at)) << 8;
        return s;
    }
    static u16 folded(u64 s) {
        while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
        return static_cast<u16>(s);
    }
    // A checksum field over [from, end) and what `s` has already: whether it
    // is right, and what it should be.
    void judge(Row row, u32 at, u32 from, u32 end, u64 s) {
        PcapField& f = add(row, 1, at, 2, u16_(at));
        if (!checks || partial || whole > held() || !has(at, 2)) return;
        const u16 without = folded(sum(from, end, s) + (0xFFFFu - u16_(at)));
        const u16 want = static_cast<u16>(~without);
        // (0 and 0xFFFF are the same sum.)
        if (want == f.num || (want == 0 && f.num == 0xFFFF) || (want == 0xFFFF && f.num == 0)) f.verdict = PcapField::kRight;
        else f.verdict = PcapField::kWrong, add(kSumWrong, 2, at, 2, row == kUdpSum && !want ? 0xFFFF : want);
    }
    // The addresses, the protocol and the length, which TCP's and UDP's checksums cover too.
    u64 pseudo(u8 protocol, u32 len) const {
        if (!checks || (out.addr_len != 4 && out.addr_len != 16)) return 0;
        return sum(out.src, out.src + out.addr_len, sum(out.dst, out.dst + out.addr_len)) + protocol + len;
    }

    void link(u32 kind);
    void ethernet(u32 at);
    void llc(u32 at);
    void vlan(u32 at);
    void sll(u32 at);
    void sll2(u32 at);
    void loopback(u32 at, bool big);
    void raw_ip(u32 at);
    void can(u32 at);
    void arp(u32 at);
    void ip4(u32 at);
    void ip6(u32 at);
    void icmp(u32 at);
    void icmp6(u32 at);
    void quoted(u32 at, void (Reader::*read)(u32 at));
    void tcp(u32 at);
    void udp(u32 at);
    void ether_type(u16 type, u32 at);
    void ip_protocol(u8 protocol, u32 at);
};

struct Carried {
    u32 value;
    const char* name;
    void (Reader::*read)(u32 at);  // (null: its name is all blit knows)
};
constexpr Carried kEtherTypes[] = {
    {0x0800, "IPv4", &Reader::ip4}, {0x0806, "ARP", &Reader::arp}, {0x86DD, "IPv6", &Reader::ip6}, {0x8100, "VLAN", &Reader::vlan}, {0x88A8, "provider VLAN", &Reader::vlan},
    {0x9100, "VLAN", &Reader::vlan}, {0x000C, "CAN", &Reader::can}, {0x000D, "CAN FD", &Reader::can},
    {0x0842, "wake on LAN", nullptr}, {0x8035, "RARP", nullptr}, {0x8137, "IPX", nullptr}, {0x8809, "slow protocols (LACP)", nullptr}, {0x8847, "MPLS", nullptr}, {0x8863, "PPPoE discovery", nullptr},
    {0x8864, "PPPoE", nullptr}, {0x888E, "802.1X", nullptr}, {0x8892, "PROFINET", nullptr}, {0x88A4, "EtherCAT", nullptr}, {0x88B5, "local experiment 1", nullptr}, {0x88B6, "local experiment 2", nullptr},
    {0x88CC, "LLDP", nullptr}, {0x88E5, "MACsec", nullptr}, {0x88F7, "PTP", nullptr}, {0x22F0, "AVTP", nullptr}, {0x9000, "loopback test", nullptr},
};
constexpr Carried kIpProtocols[] = {
    {1, "ICMP", &Reader::icmp}, {4, "IPv4", &Reader::ip4}, {6, "TCP", &Reader::tcp}, {17, "UDP", &Reader::udp}, {41, "IPv6", &Reader::ip6}, {58, "ICMPv6", &Reader::icmp6},
    {0, "hop-by-hop options", nullptr}, {2, "IGMP", nullptr}, {43, "routing", nullptr}, {44, "fragment", nullptr}, {47, "GRE", nullptr}, {50, "ESP", nullptr}, {51, "AH", nullptr},
    {59, "nothing more", nullptr}, {60, "destination options", nullptr}, {89, "OSPF", nullptr}, {103, "PIM", nullptr}, {112, "VRRP", nullptr}, {132, "SCTP", nullptr}, {136, "UDP-Lite", nullptr},
};
const Carried* carried(std::span<const Carried> table, u64 v) {
    const auto it = std::ranges::find(table, v, &Carried::value);
    return it == table.end() ? nullptr : &*it;
}
const char* ether_type_name(u64 v) {
    const Carried* c = carried(kEtherTypes, v);
    return c ? c->name : "";
}
const char* ip_protocol_name(u64 v) {
    const Carried* c = carried(kIpProtocols, v);
    return c ? c->name : "";
}

void Reader::link(u32 kind) {
    switch (kind) {
        case 1: return ethernet(0);
        case 0: return loopback(0, false);
        case 108: return loopback(0, true);
        case 12: case 14: case 101: case 228: case 229: return raw_ip(0);
        case 113: return sll(0);
        case 227: return can(0);
        case 276: return sll2(0);
        default:
            head(kUnknown, 0, 0);
            return rest(0);
    }
}

void Reader::ether_type(u16 type, u32 at) {
    if (const Carried* c = carried(kEtherTypes, type); c && c->read && nested < 8) return ++nested, (this->*c->read)(at);
    rest(at);
}

void Reader::ip_protocol(u8 protocol, u32 at) {
    out.carries = protocol;
    if (const Carried* c = carried(kIpProtocols, protocol); c && c->read && nested < 8) return ++nested, (this->*c->read)(at);
    rest(at);
}

void Reader::ethernet(u32 at) {
    if (!header(kEth, at, 14)) return;
    add(kEthDst, 1, at, 6, mac(at));
    add(kEthSrc, 1, at + 6, 6, mac(at + 6));
    addresses(at + 6, at, 6);
    const u16 type = u16_(at + 12);
    if (type >= 0x600) return add(kEthType, 1, at + 12, 2, type), ether_type(type, at + 14);
    add(kEthLen, 1, at + 12, 2, type);
    if (type && at + 14 + type < whole) whole = at + 14 + type;
    llc(at + 14);
}

void Reader::llc(u32 at) {
    if (!header(kLlc, at, 3)) return;
    add(kLlcDsap, 1, at, 1, u8_(at));
    add(kLlcSsap, 1, at + 1, 1, u8_(at + 1));
    add(kLlcControl, 1, at + 2, 1, u8_(at + 2));
    if (u8_(at) != 0xAA || u8_(at + 1) != 0xAA || !has(at, 8)) return rest(at + 3);
    out.fields.back().depth = 1;
    add(kLlcOui, 1, at + 3, 3, static_cast<u64>(u8_(at + 3)) << 16 | u16_(at + 4));
    add(kLlcType, 1, at + 6, 2, u16_(at + 6));
    ether_type(u16_(at + 6), at + 8);
}

void Reader::vlan(u32 at) {
    if (!header(kVlan, at, 4)) return;
    const u16 tag = u16_(at), type = u16_(at + 2);
    add(kVlanPriority, 1, at, 1, tag >> 13);
    add(kVlanDrop, 1, at, 1, tag >> 12 & 1);
    add(kVlanId, 1, at, 2, tag & 0xFFF);
    add(kVlanType, 1, at + 2, 2, type);
    if (type < 0x600 && type != 0x000C && type != 0x000D) return llc(at + 4);
    ether_type(type, at + 4);
}

void Reader::sll(u32 at) {
    if (!header(kSll, at, 16)) return;
    const u32 n = std::min<u32>(8, u16_(at + 4));
    add(kSllPacket, 1, at, 2, u16_(at));
    add(kSllLink, 1, at + 2, 2, u16_(at + 2));
    add(kSllAddress, 1, at + 6, n);
    add(kSllProtocol, 1, at + 14, 2, u16_(at + 14));
    ether_type(u16_(at + 14), at + 16);
}

void Reader::sll2(u32 at) {
    if (!header(kSll, at, 20)) return;
    const u32 n = std::min<u32>(8, u8_(at + 11));
    add(kSllProtocol, 1, at, 2, u16_(at));
    add(kSllInterface, 1, at + 4, 4, u32_(at + 4));
    add(kSllLink, 1, at + 8, 2, u16_(at + 8));
    add(kSllPacket, 1, at + 10, 1, u8_(at + 10));
    add(kSllAddress, 1, at + 12, n);
    ether_type(u16_(at), at + 20);
}

// (The family is in the byte order of the machine that captured it, which
// for a family, a small number, says itself.)
void Reader::loopback(u32 at, bool big) {
    if (!header(kLoop, at, 4)) return;
    u32 family = u32_(at);
    if (!big && family > 0xFFFF) family = static_cast<u32>(u8_(at)) | static_cast<u32>(u8_(at + 1)) << 8;
    add(kLoopFamily, 1, at, 4, family);
    if (family == 2 || family == 10 || family == 24 || family == 28 || family == 30) return raw_ip(at + 4);
    rest(at + 4);
}

void Reader::raw_ip(u32 at) {
    if (has(at, 1) && u8_(at) >> 4 == 6) return ip6(at);
    ip4(at);
}

void Reader::can(u32 at) {
    if (!header(kCan, at, 8)) return;
    const u32 id = u32_(at);
    const bool extended = id >> 31 & 1;
    const u32 n = std::min<u32>(u8_(at + 4), whole > at + 8 ? whole - at - 8 : 0);
    add(kCanId, 1, at, 4, id & (extended ? 0x1FFFFFFF : 0x7FF));
    add(kCanExtended, 1, at, 1, extended);
    add(kCanRemote, 1, at, 1, id >> 30 & 1);
    add(kCanError, 1, at, 1, id >> 29 & 1);
    add(kCanLen, 1, at + 4, 1, u8_(at + 4));
    add(kCanFd, 1, at + 5, 1, u8_(at + 4) > 8 || (u8_(at + 5) & 4));
    whole = at + 8 + n;
    rest(at + 8);
}

void Reader::arp(u32 at) {
    if (!header(kArp, at, 8)) return;
    const u8 hw = u8_(at + 4), ip = u8_(at + 5);
    add(kArpHardware, 1, at, 2, u16_(at));
    add(kArpProtocol, 1, at + 2, 2, u16_(at + 2));
    add(kArpOp, 1, at + 6, 2, u16_(at + 6));
    const u32 n = 8u + 2 * hw + 2 * ip;
    if (hw != 6 || ip != 4) return rest(at + 8);
    if (!has(at, n)) return void(add(whole > held() ? kNotAll : kCut, 1, held(), 0)), void(out.cut = true);
    for (PcapField& f : out.fields)
        if (f.def == kArp) f.len = n;
    add(kArpSrcMac, 1, at + 8, 6, mac(at + 8));
    add(kArpSrcIp, 1, at + 14, 4, u32_(at + 14));
    add(kArpDstMac, 1, at + 18, 6, mac(at + 18));
    add(kArpDstIp, 1, at + 24, 4, u32_(at + 24));
    addresses(at + 14, at + 24, 4);
    if (whole > at + n && held() > at + n) add(kEthTail, 0, at + n, std::min(held(), whole) - at - n);
}

void Reader::ip4(u32 at) {
    if (!begins(kIp, at, 20)) return;
    const u32 n = (u8_(at) & 15) * 4u, total = u16_(at + 2), frag = u16_(at + 6), offset = (frag & 0x1FFF) * 8;
    if (u8_(at) >> 4 != 4 || n < 20) return add(kIpVersion, 1, at, 1, u8_(at) >> 4), add(kCut, 1, at, 1), void(out.cut = true);
    out.fields.back().len = std::min(n, held() - at);
    add(kIpVersion, 1, at, 1, 4);
    add(kIpHeader, 1, at, 1, n);
    add(kIpDscp, 1, at + 1, 1, u8_(at + 1) >> 2);
    add(kIpEcn, 1, at + 1, 1, u8_(at + 1) & 3);
    add(kIpLen, 1, at + 2, 2, total);
    add(kIpId, 1, at + 4, 2, u16_(at + 4));
    add(kIpDont, 1, at + 6, 1, frag >> 14 & 1);
    add(kIpMore, 1, at + 6, 1, frag >> 13 & 1);
    add(kIpOffset, 1, at + 6, 2, offset);
    add(kIpTtl, 1, at + 8, 1, u8_(at + 8));
    add(kIpProto, 1, at + 9, 1, u8_(at + 9));
    const u32 was = whole;
    const bool was_partial = partial;
    if (has(at, n)) whole = std::min(whole, held()), partial = false, judge(kIpSum, at + 10, at, at + n, 0), whole = was, partial = was_partial;
    else add(kIpSum, 1, at + 10, 2, u16_(at + 10));
    add(kIpSrc, 1, at + 12, 4, u32_(at + 12));
    add(kIpDst, 1, at + 16, 4, u32_(at + 16));
    if (n > 20 && has(at, n)) add(kIpOptions, 1, at + 20, n - 20);
    if (!has(at, 20)) return;
    addresses(at + 12, at + 16, 4);
    // (A length of 0: left to the network card, which cuts it up. What is after its end is the frame's padding.)
    const u32 end = total ? at + total : whole;
    const bool padded = total >= n && end < whole;
    if (padded) whole = end;
    if (total && total < n) return add(kCut, 1, at + 2, 2), void(out.cut = true);
    partial = partial || (frag >> 13 & 1);
    if (offset) add(kFragment, 0, at + 6, 2), rest(at + n);
    else ip_protocol(u8_(at + 9), at + n);
    if (padded && held() > end) add(kEthTail, 0, end, held() - end);
}

void Reader::ip6(u32 at) {
    if (!header(kIp6, at, 40)) return;
    const u32 first = u32_(at), plen = u16_(at + 4);
    if (first >> 28 != 6) return add(kIp6Version, 1, at, 1, first >> 28), add(kCut, 1, at, 1), void(out.cut = true);
    add(kIp6Version, 1, at, 1, 6);
    add(kIp6Class, 1, at, 2, first >> 20 & 0xFF);
    add(kIp6Flow, 1, at + 1, 3, first & 0xFFFFF);
    add(kIp6Len, 1, at + 4, 2, plen);
    add(kIp6Next, 1, at + 6, 1, u8_(at + 6));
    add(kIp6Hops, 1, at + 7, 1, u8_(at + 7));
    add(kIp6Src, 1, at + 8, 16);
    add(kIp6Dst, 1, at + 24, 16);
    addresses(at + 8, at + 24, 16);
    const u32 end = plen ? at + 40 + plen : whole;
    const bool padded = end < whole;
    if (padded) whole = end;
    u8 next = u8_(at + 6);
    u32 p = at + 40;
    bool later = false;
    // Its extension headers, each of which says what is next.
    for (int i = 0; i < 16 && (next == 0 || next == 43 || next == 44 || next == 60); ++i) {
        if (!has(p, 8)) return void(add(whole > held() ? kNotAll : kCut, 1, std::min(p, held()), 0)), void(out.cut = true);
        const u32 n = next == 44 ? 8 : (u8_(p + 1) + 1u) * 8;
        add(kIp6Extension, 1, p, std::min(n, held() - p), next);
        if (next == 44) {
            const u16 o = u16_(p + 2);
            add(kIp6Offset, 2, p + 2, 2, o & 0xFFF8);
            add(kIp6More, 2, p + 3, 1, o & 1);
            add(kIp6Id, 2, p + 4, 4, u32_(p + 4));
            later = later || (o & 0xFFF8);
            partial = partial || (o & 1);
        }
        next = u8_(p);
        p += n;
        if (later) break;
    }
    if (later) add(kFragment, 0, p - 8, 8), rest(p);
    else ip_protocol(next, p);
    if (padded && held() > end) add(kEthTail, 0, end, held() - end);
}

void Reader::icmp(u32 at) {
    if (!begins(kIcmp, at, 8)) return;
    const u8 type = u8_(at);
    add(kIcmpType, 1, at, 1, type);
    add(kIcmpCode, 1, at + 1, 1, u8_(at + 1));
    judge(kIcmpSum, at + 2, at, std::min(whole, held()), 0);
    if (type == 0 || type == 8 || type == 13 || type == 14) add(kIcmpId, 1, at + 4, 2, u16_(at + 4)), add(kIcmpSeq, 1, at + 6, 2, u16_(at + 6));
    if (type == 5) add(kIcmpTarget, 1, at + 4, 4, u32_(at + 4));
    if (type == 3 || type == 4 || type == 5 || type == 11 || type == 12) return quoted(at + 8, &Reader::ip4);
    rest(at + 8);
}

void Reader::icmp6(u32 at) {
    if (!begins(kIcmp6, at, 8)) return;
    const u8 type = u8_(at);
    add(kIcmp6Type, 1, at, 1, type);
    add(kIcmp6Code, 1, at + 1, 1, u8_(at + 1));
    judge(kIcmp6Sum, at + 2, at, std::min(whole, held()), pseudo(58, whole - at));
    if (type == 128 || type == 129) add(kIcmp6Id, 1, at + 4, 2, u16_(at + 4)), add(kIcmp6Seq, 1, at + 6, 2, u16_(at + 6));
    if ((type == 135 || type == 136) && has(at, 24)) return add(kIcmp6Target, 1, at + 8, 16), rest(at + 24);
    if (type >= 1 && type <= 4) return quoted(at + 8, &Reader::ip6);
    rest(at + 8);
}

// The start of the packet an error is about: its headers are read, so that a
// filter finds the error by the packet's ends, but the packet stays the
// error's own.
void Reader::quoted(u32 at, void (Reader::*read)(u32 at)) {
    data(at);
    if (quoting || !out.payload_len) return rest(at);
    std::vector<PcapField> fields;  // (moved, not copied)
    fields.swap(out.fields);
    const PcapLayers own = out;
    fields.swap(out.fields);
    quoting = partial = true;
    (this->*read)(at);
    fields.swap(out.fields);
    out = own;
    fields.swap(out.fields);
}

void Reader::tcp(u32 at) {
    if (!begins(kTcp, at, 20)) return;
    const u32 n = (u8_(at + 12) >> 4) * 4u;
    const u16 flags = u16_(at + 12) & 0x1FF;
    if (has(at, 14)) out.transport = 6;
    out.sport = u16_(at), out.dport = u16_(at + 2), out.seq = u32_(at + 4), out.ack = u32_(at + 8), out.tcp_flags = static_cast<u8>(flags);
    const size_t mine = out.fields.size() - 1;
    add(kTcpSrc, 1, at, 2, out.sport);
    add(kTcpDst, 1, at + 2, 2, out.dport);
    add(kTcpSeq, 1, at + 4, 4, out.seq);
    add(kTcpAckNo, 1, at + 8, 4, out.ack);
    add(kTcpHeader, 1, at + 12, 1, n);
    add(kTcpFlags, 1, at + 12, 2, flags);
    for (u16 i = 0; i < 9; ++i) add(static_cast<Row>(kTcpF0 + i), 2, i < 8 ? at + 13 : at + 12, 1, flags >> i & 1);
    add(kTcpWindow, 1, at + 14, 2, u16_(at + 14));
    judge(kTcpSum, at + 16, at, std::min(whole, held()), pseudo(6, whole - at));
    add(kTcpUrgent, 1, at + 18, 2, u16_(at + 18));
    if (!has(at, 20)) return;
    if (n < 20) return add(kCut, 1, at + 12, 1), void(out.cut = true);
    out.fields[mine].len = std::min(n, held() - at);
    const u32 end = std::min(at + n, held());
    for (u32 p = at + 20; p < end;) {
        const u8 kind = u8_(p);
        if (kind < 2) {  // (padding, one byte each: not worth a row)
            if (!kind) break;
            ++p;
            continue;
        }
        const u32 len = p + 1 < end ? u8_(p + 1) : 0;
        if (len < 2 || p + len > end) {
            add(kCut, 1, p, end - p);
            break;
        }
        add(kTcpOption, 1, p, len, kind);
        if (kind == 2 && len == 4) add(kTcpMss, 2, p + 2, 2, u16_(p + 2));
        if (kind == 3 && len == 3) add(kTcpScale, 2, p + 2, 1, u8_(p + 2));
        if (kind == 8 && len == 10) add(kTcpTsVal, 2, p + 2, 4, u32_(p + 2)), add(kTcpTsEcho, 2, p + 6, 4, u32_(p + 6));
        p += len;
    }
    data(at + n);
    add(kTcpLen, 1, out.payload, out.payload_len, out.payload_whole);
    rest(at + n);
}

void Reader::udp(u32 at) {
    if (!begins(kUdp, at, 8)) return;
    const u32 len = u16_(at + 4);
    if (has(at, 4)) out.transport = 17;
    out.sport = u16_(at), out.dport = u16_(at + 2);
    add(kUdpSrc, 1, at, 2, out.sport);
    add(kUdpDst, 1, at + 2, 2, out.dport);
    add(kUdpLen, 1, at + 4, 2, len);
    if (len >= 8 && at + len < whole) whole = at + len;
    if (!u16_(at + 6)) add(kUdpSum, 1, at + 6, 2, 0);  // (0: none was made)
    else judge(kUdpSum, at + 6, at, std::min(whole, held()), pseudo(17, len));
    rest(at + 8);
}

std::string mac_text(u64 v) {
    char t[24];
    std::snprintf(t, sizeof t, "%02x:%02x:%02x:%02x:%02x:%02x", static_cast<unsigned>(v >> 40 & 255), static_cast<unsigned>(v >> 32 & 255), static_cast<unsigned>(v >> 24 & 255),
                  static_cast<unsigned>(v >> 16 & 255), static_cast<unsigned>(v >> 8 & 255), static_cast<unsigned>(v & 255));
    return t;
}

std::string hex_text(std::string_view b, size_t most) {
    std::string s;
    for (size_t i = 0; i < std::min(b.size(), most); ++i) {
        constexpr char kDigits[] = "0123456789abcdef";
        if (i) s += ':';
        s += kDigits[static_cast<u8>(b[i]) >> 4], s += kDigits[static_cast<u8>(b[i]) & 15];
    }
    return s + (b.size() > most ? "\xE2\x80\xA6" : "");
}

std::string_view part(std::string_view bytes, u32 at, u32 len) { return at <= bytes.size() ? bytes.substr(at, len) : std::string_view(); }

std::string flags_text(u32 flags) {
    static constexpr const char* kNames[] = {"FIN", "SYN", "RST", "PSH", "ACK", "URG", "ECE", "CWR", "NS"};
    std::string s;
    // (In the order they are said: SYN ACK, FIN ACK, PSH ACK.)
    for (const u32 i : {1u, 0u, 2u, 3u, 4u, 5u, 6u, 7u, 8u})
        if (flags >> i & 1) s += (s.empty() ? "" : " ") + std::string(kNames[i]);
    return s;
}

// The first line of data that is text ("GET / HTTP/1.1"), "" when it is not.
std::string first_line(std::string_view data) {
    std::string s;
    size_t i = 0;
    for (; i < data.size() && s.size() < 120; ) {
        const u8 c = static_cast<u8>(data[i]);
        if (c == '\r' || c == '\n') break;
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(data.data()) + i, data.size() - i);
        if ((c < 0x20 && c != '\t') || c == 0x7F || (d.cp == 0xFFFD && c != 0xEF)) return {};
        s += data.substr(i, d.len);
        i += d.len;
    }
    return s.size() >= 4 ? s : std::string();
}

std::string port_text(u16 port) {
    const char* const n = pcap_port_name(port);
    return std::to_string(port) + (*n ? " (" + std::string(n) + ")" : "");
}

const PcapField* find(const PcapLayers& l, Row row) {
    for (size_t i = l.fields.size(); i-- > 0;)
        if (l.fields[i].def == row) return &l.fields[i];
    return nullptr;
}

struct Alias {
    const char* id;
    Row rows[4];
    size_t n;
};
constexpr Alias kAliases[] = {
    {"eth.addr", {kEthSrc, kEthDst}, 2},
    {"ip.addr", {kIpSrc, kIpDst}, 2},
    {"ipv6.addr", {kIp6Src, kIp6Dst}, 2},
    {"tcp.port", {kTcpSrc, kTcpDst}, 2},
    {"udp.port", {kUdpSrc, kUdpDst}, 2},
    {"port", {kTcpSrc, kTcpDst, kUdpSrc, kUdpDst}, 4},
    {"tcp.flags.rst", {kTcpF2}, 1},
    {"tcp.flags.psh", {kTcpF3}, 1},
    {"vlan.pcp", {kVlanPriority}, 1},
    {"tcp.seq_raw", {kTcpSeq}, 1},
    {"tcp.ack_raw", {kTcpAckNo}, 1},
    {"tcp.window_size_value", {kTcpWindow}, 1},
    {"tcp.options.mss_val", {kTcpMss}, 1},
};

}  // namespace

const char* pcap_port_name(u64 port) { return named(kPorts, port); }

void pcap_dissect(u32 link, std::string_view bytes, u32 wire_len, bool checks, PcapLayers* out) {
    std::vector<PcapField> fields = std::move(out->fields);
    fields.clear();
    *out = {};
    out->fields = std::move(fields);
    Reader r{bytes, *out, checks, std::max(wire_len, static_cast<u32>(bytes.size()))};
    r.link(link);
}

std::span<const PcapFieldDef> pcap_field_defs() { return kDefs; }

std::vector<u16> pcap_fields_named(std::string_view id) {
    for (u16 i = 0; i < kRows; ++i)
        if (id == kDefs[i].id) return {i};
    for (const Alias& a : kAliases)
        if (id == a.id) return std::vector<u16>(a.rows, a.rows + a.n);
    return {};
}

std::string pcap_field_like(std::string_view id) {
    // The least letters changed, added or taken away, a third of them at most.
    std::string best;
    size_t least = std::max<size_t>(2, id.size() / 3) + 1;
    const auto near = [&](std::string_view name) {
        std::vector<size_t> row(name.size() + 1);
        for (size_t j = 0; j <= name.size(); ++j) row[j] = j;
        for (size_t i = 1; i <= id.size(); ++i) {
            size_t over = row[0];
            row[0] = i;
            for (size_t j = 1; j <= name.size(); ++j) {
                const size_t was = row[j];
                row[j] = std::min({row[j] + 1, row[j - 1] + 1, over + (id[i - 1] != name[j - 1])});
                over = was;
            }
        }
        if (row.back() < least) least = row.back(), best = name;
    };
    if (id.size() > 64) return {};
    for (const PcapFieldDef& d : kDefs) near(d.id);
    for (const Alias& a : kAliases) near(a.id);
    return best;
}

u16 pcap_checksum_wrong() { return kSumWrong; }

std::string pcap_address(std::string_view bytes, u32 at, u8 len) {
    const std::string_view b = part(bytes, at, len);
    if (!len || b.size() < len) return {};
    if (len == 6) return std::ranges::all_of(b, [](char c) { return c == '\xFF'; }) ? "broadcast" : hex_text(b, 6);
    char t[INET6_ADDRSTRLEN] = {};
    return ::inet_ntop(len == 4 ? AF_INET : AF_INET6, b.data(), t, sizeof t) ? t : std::string();
}

std::string pcap_field_value(const PcapField& f, std::string_view bytes) {
    const PcapFieldDef& d = kDefs[f.def];
    switch (d.kind) {
        case PcapKind::kHead: case PcapKind::kSays: return {};
        case PcapKind::kDec: return std::to_string(f.num);
        case PcapKind::kHex: return hex_u64(f.num, f.def == kCanId ? 3 : static_cast<int>(std::min<u32>(f.len, 8) * 2));
        case PcapKind::kFlag: return f.num ? "1" : "0";
        case PcapKind::kMac: return mac_text(f.num);
        case PcapKind::kIp4: return pcap_address(bytes, f.at, 4);
        case PcapKind::kIp6: return pcap_address(bytes, f.at, 16);
        case PcapKind::kBytes: return hex_text(part(bytes, f.at, f.len), 32);
    }
    return {};
}

std::string pcap_field_text(const PcapField& f, const PcapLayers& l, std::string_view bytes) {
    const PcapFieldDef& d = kDefs[f.def];
    std::string s = d.label;
    if (d.kind == PcapKind::kSays) return s;
    if (d.kind == PcapKind::kHead) {
        // (The two ends of the first of these after it: its own.)
        const auto own = [&](Row row) -> std::string {
            for (const PcapField* p = &f + 1; p < l.fields.data() + l.fields.size() && p->depth; ++p)
                if (p->def == row) return pcap_field_value(*p, bytes);
            return {};
        };
        const auto ends = [&](Row a, Row b) {
            const std::string x = own(a), y = own(b);
            if (!x.empty() && !y.empty()) s += ", " + x + " \xE2\x86\x92 " + y;
        };
        if (f.def == kEth) ends(kEthSrc, kEthDst);
        if (f.def == kIp) ends(kIpSrc, kIpDst);
        if (f.def == kIp6) ends(kIp6Src, kIp6Dst);
        if (f.def == kTcp) ends(kTcpSrc, kTcpDst);
        if (f.def == kUdp) ends(kUdpSrc, kUdpDst);
        if (f.def == kArp) ends(kArpSrcIp, kArpDstIp);
        if (f.def == kVlan) s += ", " + own(kVlanId);
        if (f.def == kCan) s += ", " + own(kCanId);
        return s;
    }
    if (f.def == kData || f.def == kEthTail) return s + ", " + std::to_string(f.len) + (f.len == 1 ? " byte" : " bytes");
    if (f.def == kSumWrong) return s + ", " + pcap_field_value(f, bytes) + ": damaged on the way, or left to the network card of the machine that sent it";
    if (d.kind == PcapKind::kFlag) return s + (f.num ? ": yes" : ": no");
    s += (std::string_view(d.label).ends_with("the") ? " " : ": ") + pcap_field_value(f, bytes);
    if (d.unit) s += std::string(" ") + (f.num == 1 && std::string_view(d.unit) == "bytes" ? "byte" : d.unit);
    if (d.names)
        if (const char* const n = d.names(f.num); *n) s += " (" + std::string(n) + ")";
    if (d.kind == PcapKind::kMac && f.num == 0xFFFFFFFFFFFF) s += " (broadcast)";
    if (f.def == kTcpFlags) s += f.num ? " (" + flags_text(static_cast<u32>(f.num)) + ")" : "";
    if (f.verdict == PcapField::kRight) s += ", right";
    if (f.verdict == PcapField::kWrong) s += ", wrong";
    return s;
}

std::string pcap_field_filter(const PcapField& f, std::string_view bytes) {
    const PcapFieldDef& d = kDefs[f.def];
    if (d.kind == PcapKind::kHead || d.kind == PcapKind::kSays || f.def == kSumWrong) return d.id;
    if (d.kind == PcapKind::kFlag) return (f.num ? "" : "!") + std::string(d.id);
    if (d.kind == PcapKind::kBytes) return std::string(d.id) + " contains " + hex_text(part(bytes, f.at, std::min<u32>(f.len, 8)), 8);
    return std::string(d.id) + " == " + (d.kind == PcapKind::kMac ? hex_text(part(bytes, f.at, 6), 6) : pcap_field_value(f, bytes));
}

std::string pcap_protocol(const PcapLayers& l) {
    switch (l.inner) {
        case kEth: case kVlan: case kLlc: case kSll: {
            // Its type's name, where blit knows no more of it than that ("LLDP").
            for (const Row row : {kLlcType, kVlanType, kSllProtocol, kEthType})
                if (const PcapField* f = find(l, row))
                    if (const char* const n = ether_type_name(f->num); *n) return n;
            return l.inner == kEth ? "Ethernet" : l.inner == kVlan ? "VLAN" : l.inner == kLlc ? "LLC" : "SLL";
        }
        case kIp: case kIp6: {
            const char* const n = l.carries ? ip_protocol_name(l.carries) : "";
            return *n ? n : l.inner == kIp ? "IPv4" : "IPv6";
        }
        case kArp: return "ARP";
        case kIcmp: return "ICMP";
        case kIcmp6: return "ICMPv6";
        case kTcp: return "TCP";
        case kUdp: return "UDP";
        case kCan: {
            const PcapField* f = find(l, kCanFd);
            return f && f->num ? "CAN FD" : "CAN";
        }
        case kLoop: return "loopback";
        default: return "";
    }
}

std::string pcap_info(const PcapLayers& l, std::string_view bytes) {
    std::string s;
    const auto value = [&](Row row) {
        const PcapField* f = find(l, row);
        return f ? pcap_field_value(*f, bytes) : std::string();
    };
    const auto name = [&](Row row) {
        const PcapField* f = find(l, row);
        if (!f) return std::string();
        const char* const n = kDefs[row].names(f->num);
        return *n ? std::string(n) : "type " + std::to_string(f->num);
    };
    if (l.transport == 6 || l.transport == 17) {
        s = port_text(l.sport) + " \xE2\x86\x92 " + port_text(l.dport);
        if (l.transport == 6) s += " [" + flags_text(l.tcp_flags) + "]";
        if (l.payload_whole || l.transport == 17) s += " " + std::to_string(l.payload_whole) + (l.payload_whole == 1 ? " byte" : " bytes");
        if (const std::string t = first_line(part(bytes, l.payload, l.payload_len)); !t.empty()) s += ": " + t;
    } else if (l.inner == kArp) {
        const std::string src = value(kArpSrcIp), dst = value(kArpDstIp);
        const PcapField* const op = find(l, kArpOp);
        if (src.empty() || !op) s = name(kArpOp);
        else if (op->num == 1) s = src == dst ? src + " says it is there" : "who has " + dst + "? " + src + " asks";
        else s = src + " is at " + value(kArpSrcMac);
    } else if (l.inner == kIcmp || l.inner == kIcmp6) {
        const bool six = l.inner == kIcmp6;
        s = name(six ? kIcmp6Type : kIcmpType);
        if (const std::string q = value(six ? kIcmp6Seq : kIcmpSeq); !q.empty()) s += ", id " + value(six ? kIcmp6Id : kIcmpId) + ", seq " + q;
        if (const std::string t = value(kIcmp6Target); !t.empty()) s += ", " + t;
    } else if (l.inner == kCan) {
        s = value(kCanId) + "  " + hex_text(part(bytes, l.payload, l.payload_len), 64);
    } else if (find(l, kFragment)) {
        const PcapField* const o = find(l, l.inner == kIp ? kIpOffset : kIp6Offset);
        s = "a fragment, from byte " + std::to_string(o ? o->num : 0) + ", " + std::to_string(l.payload_whole) + " bytes";
    } else if (!l.cut) {
        s = std::to_string(l.payload_whole) + (l.payload_whole == 1 ? " byte" : " bytes");
    }
    if (l.cut) s += (s.empty() ? "" : ", ") + std::string("its bytes end inside a header");
    return s;
}

}  // namespace blit

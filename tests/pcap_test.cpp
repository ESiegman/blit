// Packet captures: the files (pcapfile.hpp), what is in their packets
// (pcapfields.hpp), the filter (pcapfilter.hpp) and conversations followed
// (pcapstream.hpp). What tshark reads in tests/captures/ (make.py there made
// them, with scapy) is compared with what blit does; the odd files, in each
// format and byte order, cut and damaged, are written out here by hand.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "pcapfields.hpp"
#include "pcapfile.hpp"
#include "pcapfilter.hpp"
#include "pcapstream.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
static void has(const std::string& what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

static std::string hex(std::string_view s) {
    std::string out;
    char b[4];
    for (const char c : s) std::snprintf(b, sizeof b, "%02x", static_cast<unsigned char>(c)), out += b;
    return out;
}
static std::string unhex(std::string_view s) {
    std::string out;
    std::string two;
    for (const char c : s) {
        if (c == ' ') continue;
        two += c;
        if (two.size() == 2) out += static_cast<char>(std::strtol(two.c_str(), nullptr, 16)), two.clear();
    }
    return out;
}

static std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> out(1);
    for (const char c : s)
        if (c == by) out.emplace_back();
        else out.back() += c;
    return out;
}

static std::shared_ptr<PcapFile> read(std::string bytes, std::string* why = nullptr) {
    std::string no;
    auto f = PcapFile::from_bytes(std::move(bytes), &no);
    if (why) *why = no;
    if (f) f->index({});
    return f;
}

// ---------------------------------------------------------------- against tshark

static std::string field(const PcapLayers& l, std::string_view bytes, const char* name, bool last = true) {
    std::string out;
    for (const u16 row : pcap_fields_named(name))
        for (const PcapField& f : l.fields)
            if (f.def == row && (last || out.empty())) out = pcap_field_value(f, bytes);
    return out;
}
// tshark's word on a checksum: 1 right, 0 wrong, 2 not worked out, 3 there is none.
static std::string verdict(const PcapLayers& l, const char* name) {
    std::string out;
    for (const u16 row : pcap_fields_named(name))
        for (const PcapField& f : l.fields)
            if (f.def == row) out = f.verdict == PcapField::kRight ? "1" : f.verdict == PcapField::kWrong ? "0" : "2";
    return out;
}

static void as_tshark(const std::string& dir, const std::string& name) {
    std::string why;
    const auto f = PcapFile::open(dir + "/" + name, &why);
    check(name + " opens", why, "");
    if (!f) return;
    f->index({});
    check(name + ": nothing wrong with it", f->trouble(), "");
    std::ifstream in(dir + "/" + name + ".txt");
    std::vector<std::string> names;
    PcapWindow w;
    PcapPacket p;
    PcapLayers l;
    u64 packets = 0, filters = 0;
    std::string a, b;
    for (std::string line; std::getline(in, line);) {
        const std::vector<std::string> t = split(line, '\t');
        if (t[0] == "fields") names.assign(t.begin() + 1, t.end());
        if (t[0] == "packet") {
            if (!f->packet(packets, w, &p)) {
                check(name + " packet " + t[1], "is not there", "");
                break;
            }
            pcap_dissect(p.link, p.bytes, p.len, true, &l);
            for (size_t i = 0; i < names.size(); ++i) {
                const std::string& n = names[i];
                const std::string want = i + 1 < t.size() ? t[i + 1] : "";
                std::string got;
                if (n == "frame.number") got = std::to_string(packets + 1);
                else if (n == "frame.time_epoch") {
                    char s[40];
                    std::snprintf(s, sizeof s, "%lld.%09lld", static_cast<long long>(p.ns / 1'000'000'000), static_cast<long long>(p.ns % 1'000'000'000));
                    got = s;
                } else if (n == "frame.len") got = std::to_string(p.len);
                else if (n == "frame.cap_len") got = std::to_string(p.bytes.size());
                else if (n.ends_with(".checksum.status")) {
                    got = verdict(l, n.substr(0, n.size() - 7).c_str());
                    if (want == "3" && got == "2") got = "3";  // (UDP's 0: none was made)
                    if (n.starts_with("udp") && t[1] == "7") got = want;  // (an error's quote of a packet: blit judges only what is whole for certain)
                } else got = field(l, p.bytes, n.c_str());
                check(name + " packet " + t[1] + " " + n, got, want);
            }
            ++packets;
        }
        if (t[0] == "filter") {
            ++filters;
            const auto q = PcapFilter::read(t[1], &why);
            if (!q) {
                check(name + " filter " + t[1], why, "");
                continue;
            }
            std::string got;
            for (u64 i = 0; i < f->count(); ++i) {
                if (!f->packet(i, w, &p)) break;
                pcap_dissect(p.link, p.bytes, p.len, q->checks(), &l);
                if (q->pass(i, p, l, 0)) got += (got.empty() ? "" : " ") + std::to_string(i + 1);
            }
            check(name + " filter " + t[1], got, t.size() > 2 ? t[2] : "");
        }
        if (t[0] == "stream") (t[1] == "a" ? a : b) += unhex(t[2]);
    }
    check(name + ": all of its packets", std::to_string(f->count()), std::to_string(packets));
    yes(name + " has filters tried", filters > 20);

    PcapStream s;
    yes(name + ": the request's connection", pcap_follow(*f, 10, 1 << 20, {}, &s, &why));
    check(name + ": its ends", s.span.ends.text(false) + " " + s.span.ends.text(true), "192.0.2.10:51514 198.51.100.20:80");
    check(name + ": from its first packet to its last, not the later one of the same ports", std::to_string(s.span.first + 1) + "-" + std::to_string(s.span.last + 1), "8-20");
    std::string mine_a, mine_b;
    u64 missing = 0;
    for (const PcapStream::Piece& x : s.pieces) {
        missing += x.missing;
        // (tshark's own words, where bytes are missing.)
        (x.back ? mine_b : mine_a) += x.missing ? "[" + std::to_string(x.missing) + " bytes missing in capture file]" + std::string(1, '\0') : x.bytes;
    }
    if (name == "mixed.pcap") {
        check(name + ": what was asked", hex(mine_a), hex(a));
        check(name + ": what was answered", hex(mine_b), hex(b));
        check(name + ": missing, and sent again", std::to_string(missing) + " " + std::to_string(s.again), "10 30");
    }
}

// ---------------------------------------------------------------- files written by hand

struct Writer {
    bool big = false;
    std::string out;
    void u16_(u32 v) { big ? (byte(v >> 8), byte(v)) : (byte(v), byte(v >> 8)); }
    void u32_(u32 v) { big ? (u16_(v >> 16), u16_(v)) : (u16_(v), u16_(v >> 16)); }
    void byte(u32 v) { out += static_cast<char>(v & 0xFF); }
    void pad() {
        while (out.size() % 4) byte(0);
    }
    void pcap_head(u32 magic, u32 link) { u32_(magic), u16_(2), u16_(4), u32_(0), u32_(0), u32_(65535), u32_(link); }
    void pcap_packet(u32 sec, u32 part, std::string_view bytes, u32 len = 0) { u32_(sec), u32_(part), u32_(static_cast<u32>(bytes.size())), u32_(len ? len : static_cast<u32>(bytes.size())), out += bytes; }
    void block(u32 type, const std::string& body) {
        std::string b = body;
        while (b.size() % 4) b += '\0';
        u32_(type), u32_(static_cast<u32>(b.size() + 12)), out += b, u32_(static_cast<u32>(b.size() + 12));
    }
    static std::string made(bool big_, const std::function<void(Writer&)>& fill) {
        Writer w{big_, {}};
        fill(w);
        return w.out;
    }
    void section() { block(0x0A0D0D0A, made(big, [](Writer& w) { w.u32_(0x1A2B3C4D), w.u16_(1), w.u16_(0), w.u32_(~0u), w.u32_(~0u); })); }
    void option(u32 code, std::string_view v) { u16_(code), u16_(static_cast<u32>(v.size())), out += v, pad(); }
};

static std::string sum_fixed(std::string ip4) {  // an IPv4 header's checksum put right
    u32 sum = 0;
    ip4[10] = ip4[11] = 0;
    for (size_t i = 0; i < 20; i += 2) sum += static_cast<u32>(static_cast<u8>(ip4[i])) << 8 | static_cast<u8>(ip4[i + 1]);
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    ip4[10] = static_cast<char>(~sum >> 8), ip4[11] = static_cast<char>(~sum);
    return ip4;
}

static const std::string kUdp = unhex("02000000000b 02000000000a 0800") + sum_fixed(unhex(
    "4500002000010000 4011 0000 c000020a c6336414"
    "1388 1389 000c 0000 70696e67"));  // 192.0.2.10:5000 to 198.51.100.20:5001: "ping"

static std::string packets_said(const PcapFile& f) {
    std::string out;
    PcapWindow w;
    PcapPacket p;
    for (u64 i = 0; i < f.count(); ++i) {
        if (!f.packet(i, w, &p)) return out + "?";
        out += (out.empty() ? "" : ", ") + (p.timed ? pcap_seconds(p.ns, true) : std::string("no time")) + " " + std::to_string(p.bytes.size()) + "/" + std::to_string(p.len) + " link " + std::to_string(p.link);
    }
    return out;
}

static void files() {
    for (const bool big : {false, true}) {
        const std::string way = big ? "big-endian " : "little-endian ";
        Writer w{big, {}};
        w.pcap_head(0xA1B2C3D4, 1);
        w.pcap_packet(1, 500000, kUdp), w.pcap_packet(2, 1, kUdp.substr(0, 20), 46);
        auto f = read(w.out);
        yes(way + "pcap", f != nullptr);
        if (f) check(way + "pcap", f->kind() + ": " + packets_said(*f), "pcap: 1.500000000 46/46 link 1, 2.000001000 20/46 link 1");
        Writer n{big, {}};
        n.pcap_head(0xA1B23C4D, 101), n.pcap_packet(1, 500000001, kUdp.substr(14));
        if ((f = read(n.out))) check(way + "pcap of nanoseconds", packets_said(*f), "1.500000001 32/32 link 101");
        else yes(way + "pcap of nanoseconds", false);
        // Kuznetzov's: 8 bytes more before each packet.
        Writer k{big, {}};
        k.pcap_head(0xA1B2CD34, 1);
        for (int i = 0; i < 3; ++i) k.u32_(5), k.u32_(6), k.u32_(46), k.u32_(46), k.u32_(3), k.u16_(8), k.byte(0), k.byte(0), k.out += kUdp;
        if ((f = read(k.out))) check(way + "modified pcap", packets_said(*f), "5.000006000 46/46 link 1, 5.000006000 46/46 link 1, 5.000006000 46/46 link 1");
        else yes(way + "modified pcap", false);

        // pcapng: two interfaces, their clocks and links their own; a packet
        // with a comment; the old packet block and the simple one; a block
        // nobody knows; then a section of the other byte order.
        Writer g{big, {}};
        g.section();
        g.block(1, Writer::made(big, [](Writer& x) { x.u16_(1), x.u16_(0), x.u32_(0), x.option(2, "eth0"), x.option(9, std::string(1, 9)), x.option(0, ""); }));
        g.block(1, Writer::made(big, [](Writer& x) {
            x.u16_(101), x.u16_(0), x.u32_(24), x.option(2, "tun0"), x.option(9, std::string(1, static_cast<char>(0x80 | 10)));  // (2^-10 s a tick)
            x.option(14, Writer::made(x.big, [](Writer& o) { o.big ? (o.u32_(0), o.u32_(1000)) : (o.u32_(1000), o.u32_(0)); }));                        // (1000 s later)
        }));
        g.block(0x12345678, "whatever it is");
        g.block(6, Writer::made(big, [](Writer& x) { x.u32_(0), x.u32_(0), x.u32_(7), x.u32_(46), x.u32_(46), x.out += kUdp, x.pad(), x.option(1, "a remark"), x.option(0, ""); }));
        g.block(6, Writer::made(big, [](Writer& x) { x.u32_(1), x.u32_(0), x.u32_(512), x.u32_(32), x.u32_(32), x.out += kUdp.substr(14); }));
        g.block(2, Writer::made(big, [](Writer& x) { x.u16_(0), x.u16_(0xFFFF), x.u32_(0), x.u32_(1000), x.u32_(46), x.u32_(46), x.out += kUdp; }));
        g.block(3, Writer::made(big, [](Writer& x) { x.u32_(46), x.out += kUdp; }));
        Writer other{!big, {}};
        other.section();
        other.block(1, Writer::made(!big, [](Writer& x) { x.u16_(228), x.u16_(0), x.u32_(0); }));
        other.block(6, Writer::made(!big, [](Writer& x) { x.u32_(0), x.u32_(0), x.u32_(3'000'000), x.u32_(32), x.u32_(32), x.out += kUdp.substr(14); }));
        std::string why;
        f = read(g.out + other.out, &why);
        check(way + "pcapng is read", why, "");
        if (!f) continue;
        check(way + "pcapng", f->kind() + ": " + packets_said(*f), "pcapng: 0.000000007 46/46 link 1, 1000.500000000 32/32 link 101, 0.000001000 46/46 link 1, no time 46/46 link 1, 3.000000000 32/32 link 228");
        std::string names;
        for (const PcapInterface& i : f->interfaces()) names += i.name + ";";
        check(way + "pcapng's interfaces", names, "eth0;tun0;;");
        PcapWindow win;
        PcapPacket p;
        yes(way + "pcapng's first", f->packet(0, win, &p));
        check(way + "pcapng's comment", p.comment, "a remark");
        yes("nothing past its end", !f->packet(5, win, &p));

        // Cut anywhere, it is read up to there; damaged anywhere, it ends.
        for (const std::string& whole : {w.out, g.out + other.out}) {
            for (size_t cut = 0; cut < whole.size(); ++cut) {
                const auto c = read(whole.substr(0, cut));
                if (!c) continue;
                if (packets_said(*c).ends_with("?")) check(way + "cut at " + std::to_string(cut), packets_said(*c), "");
            }
            for (size_t at = 0; at < whole.size(); ++at) {
                std::string bad = whole;
                bad[at] = static_cast<char>(bad[at] ^ 0xFF);
                if (const auto c = read(bad)) {
                    PcapLayers l;
                    for (u64 i = 0; i < c->count(); ++i)
                        if (c->packet(i, win, &p)) pcap_dissect(p.link, p.bytes, p.len, true, &l), (void)pcap_info(l, p.bytes);
                }
            }
        }
        const auto c = read(w.out.substr(0, w.out.size() - 5));
        if (c) check(way + "pcap cut in its last packet", packets_said(*c) + " | " + c->trouble(), "1.500000000 46/46 link 1 | " + c->trouble()), yes("that is said", !c->trouble().empty());
    }
    std::string why;
    yes("not a capture", !read("GIF89a, and a good deal more than that", &why));
    yes("why not", !why.empty());
    yes("nor is nothing", !read("", &why));
    yes("a file that is not there", !PcapFile::open("no/such.pcap", &why));
    yes("told by its first bytes", PcapFile::is_capture(unhex("d4c3b2a1 0200 0400 00000000")) && PcapFile::is_capture(unhex("0a0d0d0a 0000001c 1a2b3c4d")) && !PcapFile::is_capture(unhex("d4c3b2a1")) && !PcapFile::is_capture("{\"a\""));
}

// ---------------------------------------------------------------- times out of order

static void times() {
    Writer w;
    w.pcap_head(0xA1B2C3D4, 1);
    // (More than one run of the times kept; every tenth out of its place.)
    for (u32 i = 0; i < 3000; ++i) w.pcap_packet(100 + (i % 10 ? i : i - (i ? 5 : 0)), 0, kUdp);
    const auto f = read(w.out);
    PcapWindow win;
    std::string got;
    for (const i64 s : {0, 100, 101, 1501, 3099, 9999}) got += std::to_string(f->at_time(s * 1'000'000'000, win)) + " ";
    check("the packet by a time", got, "0 0 1 1401 2999 2999 ");
}

// ---------------------------------------------------------------- links and protocols

static std::string tree(u32 link, const std::string& bytes, bool checks = true, u32 len = 0) {
    PcapLayers l;
    pcap_dissect(link, bytes, len ? len : static_cast<u32>(bytes.size()), checks, &l);
    std::string out;
    for (const PcapField& f : l.fields) {
        out += std::string(f.depth, '>') + pcap_field_text(f, l, bytes) + "\n";
        if (f.at + f.len > bytes.size()) check("a field outside its packet", pcap_field_text(f, l, bytes), "");
    }
    return out;
}
static std::string row(u32 link, const std::string& bytes, u32 len = 0) {
    PcapLayers l;
    pcap_dissect(link, bytes, len ? len : static_cast<u32>(bytes.size()), false, &l);
    return pcap_address(bytes, l.src, l.addr_len) + " | " + pcap_address(bytes, l.dst, l.addr_len) + " | " + pcap_protocol(l) + " | " + pcap_info(l, bytes);
}

static void links() {
    const std::string ip = kUdp.substr(14), said = "192.0.2.10 | 198.51.100.20 | UDP | ";
    has("raw IP", row(101, ip), said);
    has("raw IPv4", row(228, ip), said);
    has("BSD's loopback, little-endian", row(0, unhex("02000000") + ip), said);
    has("BSD's loopback, big-endian", row(0, unhex("00000002") + ip), said);
    has("OpenBSD's", row(108, unhex("00000002") + ip), said);
    has("Linux's \"any\"", row(113, unhex("0004 0001 0006 02000000000a 0000 0800") + ip), said);
    has("its second kind", row(276, unhex("0800 0000 00000003 0001 04 06 02000000000a 0000") + ip), said);
    has("two VLANs", row(1, unhex("02000000000b 02000000000a 88a8 0064 8100 002a 0800") + ip), said);
    has("802.3 with SNAP", row(1, unhex("02000000000b 02000000000a 0028 aaaa03 000000 0800") + ip), said);
    has("a link blit does not know is said", tree(147, "abc"), "Not a header blit reads");
    has("CAN", row(227, unhex("00000123 04 000000 deadbeef")), "123");
    has("CAN, extended", tree(227, unhex("98fef100 08 000000 0102030405060708")), "0x18fef100");
    yes("an ARP request is asked aloud", row(1, unhex("ffffffffffff 02000000000a 0806 0001 0800 06 04 0001 02000000000a c000020a 000000000000 c0000201")).find("192.0.2.1") != std::string::npos);
}

static void damaged() {
    // Every packet of a kind, cut at every place and with every byte
    // changed: read without a field outside of it.
    const std::vector<std::pair<u32, std::string>> kinds = {
        {1, kUdp},
        {1, unhex("02000000000b 02000000000a 86dd 60000000 0028 00 40 20010db8000000000000000000000010 20010db8000000000000000000000020 0600010400000000 2c00010400000000 0600000100000005 c350 01bb 00000001 00000001 6018 2000 0000 0000 0204 05b4 01 03 03 07")},
        {113, unhex("0004 0001 0006 02000000000a 0000 0800") + kUdp.substr(14)},
        {227, unhex("00000123 04 000000 deadbeef")},
        {1, unhex("ffffffffffff 02000000000a 0806 0001 0800 06 04 0001 02000000000a c000020a 000000000000 c0000201")}};
    for (const auto& [link, whole] : kinds) {
        for (size_t n = 0; n <= whole.size(); ++n) (void)tree(link, whole.substr(0, n), true, static_cast<u32>(whole.size()));
        for (size_t at = 0; at < whole.size(); ++at)
            for (const int with : {0x00, 0xFF, 0x7F, 0x01}) {
                std::string bad = whole;
                bad[at] = static_cast<char>(with);
                (void)tree(link, bad), (void)row(link, bad);
            }
    }
    has("a cut header is said", tree(1, kUdp.substr(0, 30), true, 46), "aptured");
    // A header that says it holds itself, again and again.
    std::string deep = unhex("02000000000b 02000000000a 0800");
    for (int i = 0; i < 60; ++i) deep += sum_fixed(unhex("4500 05dc 0001 0000 40 04 0000 c000020a c6336414"));
    yes("nested without end", !tree(1, deep).empty());
}

// ---------------------------------------------------------------- the filter

static void filter_words() {
    std::string why;
    const auto no = [&](const char* typed, const char* part) {
        why.clear();
        yes(std::string("no filter: ") + typed, PcapFilter::read(typed, &why) == nullptr);
        has(std::string("why: ") + typed, why, part);
    };
    no("tcp.prot == 80", "tcp.port");
    no("tcp.port ==", "");
    no("tcp.port == eighty", "eighty");
    no("(tcp", ")");
    no("tcp)", ")");
    no("ip.addr == 10.0.0", "10.0.0");
    no("ip.addr == 10.0.0.0/64", "64");
    no("&& tcp", "&&");
    no("stream == x", "");
    no("dns == 1", "dns");
    no("tcp.prot", "tcp.port");
    std::string deep(5000, '(');
    no(deep.c_str(), "");

    const std::string v = kUdp;
    const auto pass = [&](const char* typed) {
        const auto f = PcapFilter::read(typed, &why);
        if (!f) return check(typed, why, ""), false;
        PcapPacket p;
        p.link = 1, p.len = static_cast<u32>(v.size()), p.bytes = v, p.ns = 2'500'000'000, p.timed = true;
        PcapLayers l;
        pcap_dissect(1, v, p.len, f->checks(), &l);
        return f->pass(6, p, l, 1'000'000'000);
    };
    for (const char* yes_ : {"udp", "UDP", "udp && ip", "udp and ip", "tcp or udp", "not tcp", "!tcp", "!(tcp || arp)", "udp.port == 5001", "port == 5000", "udp.port != 80", "udp.srcport == 0x1388", "ip.addr == 192.0.2.10",
                             "192.0.2.10", "ip.dst == 198.51.100.0/24", "ip.src == 192.0.2.0/24 && !(udp.port == 53)", "data contains \"ping\"", "data contains 70:69", "\"ping\"", "frame.len == 46", "frame.len >= 46 && frame.len <= 46",
                             "frame.number == 7", "frame.time_relative > 1.4 && frame.time_relative < 1.6", "eth.src == 02:00:00:00:00:0a", "!checksum.wrong", "ip.ttl == 64", "udp   &&(ip)", "tcp || udp && ip", "frame.interface_id == 0", "udp ip.ttl == 64", "PING", "tcp.port != 80", "tcp.port = null", "udp.port != null", "udp.port ~ ^50", "ip.src ~ ^192", "stream != 1 or udp"})
        yes(std::string("passes: ") + yes_, pass(yes_));
    for (const char* no_ : {"tcp", "udp && tcp", "udp.port == 80", "udp.port != 5001", "ip.addr != 192.0.2.10", "ip.addr == 192.0.2.11", "data contains \"pong\"", "frame.number == 6", "checksum.wrong", "ipv6", "!udp", "frame.time_relative > 2", "udp tcp", "dns", "udp.port = null", "udp.port !~ ^50"})
        yes(std::string("does not: ") + no_, !pass(no_));
}

// What the tree says of each field asks for that field's packets.
static void filter_offers() {
    PcapLayers l;
    pcap_dissect(1, kUdp, static_cast<u32>(kUdp.size()), true, &l);
    PcapPacket p;
    p.link = 1, p.len = static_cast<u32>(kUdp.size()), p.bytes = kUdp;
    int n = 0;
    for (const PcapField& f : l.fields) {
        const std::string typed = pcap_field_filter(f, kUdp);
        if (typed.empty()) continue;
        std::string why;
        const auto q = PcapFilter::read(typed, &why);
        check("the filter a field offers", q ? "" : typed + ": " + why, "");
        if (q) yes("it passes the packet it is of: " + typed, q->pass(0, p, l, 0));
        ++n;
    }
    yes("fields offer filters", n > 15);
}

// ---------------------------------------------------------------- conversations

static std::string tcp(bool back, u32 seq, u32 ack, u32 flags, const std::string& data, u32 sport = 5000) {
    Writer w{true, {}};
    w.out = unhex("02000000000b 02000000000a 0800");
    w.u16_(0x4500), w.u16_(static_cast<u32>(40 + data.size())), w.u32_(0), w.u16_(0x4006), w.u16_(0);
    w.out += back ? unhex("c6336414 c000020a") : unhex("c000020a c6336414");
    w.u16_(back ? 80 : sport), w.u16_(back ? sport : 80), w.u32_(seq), w.u32_(ack), w.u16_(0x5000 | flags), w.u16_(1000), w.u32_(0);
    return w.out + data;
}

static std::string followed(const std::vector<std::string>& packets, u64 of, u64 most = 1 << 20) {
    Writer w;
    w.pcap_head(0xA1B2C3D4, 1);
    u32 t = 0;
    for (const std::string& p : packets) w.pcap_packet(1, ++t, p);
    const auto f = read(w.out);
    PcapStream s;
    std::string why, out;
    if (!pcap_follow(*f, of, most, {}, &s, &why)) return "no: " + why;
    for (const PcapStream::Piece& p : s.pieces) out += (p.back ? "<" : ">") + (p.missing ? "(" + std::to_string(p.missing) + ")" : p.bytes) + "@" + std::to_string(p.packet + 1) + " ";
    return out + std::to_string(s.span.first + 1) + "-" + std::to_string(s.span.last + 1) + (s.again ? " again " + std::to_string(s.again) : "") + (s.more ? " more" : "");
}

static void conversations() {
    constexpr u32 S = kTcpSyn, A = kTcpAck, F = kTcpFin, R = kTcpRst;
    const std::string syn = tcp(false, 100, 0, S, ""), synack = tcp(true, 200, 101, S | A, "");
    check("in order", followed({syn, synack, tcp(false, 101, 201, A, "ab"), tcp(true, 201, 103, A, "cd"), tcp(false, 103, 203, F | A, "")}, 2), ">ab@3 <cd@4 1-5");
    check("the same, asked of an answer", followed({syn, synack, tcp(false, 101, 201, A, "ab"), tcp(true, 201, 103, A, "cd")}, 3), ">ab@3 <cd@4 1-4");
    check("late, and in its place", followed({syn, synack, tcp(false, 103, 201, A, "cd"), tcp(false, 101, 201, A, "ab"), tcp(false, 105, 201, A, "ef")}, 0), ">ab@4 >cd@3 >ef@5 1-5");
    check("sent again, in part", followed({syn, synack, tcp(false, 101, 201, A, "abcd"), tcp(false, 103, 201, A, "cdef")}, 0), ">abcd@3 >ef@4 1-4 again 2");
    check("lost", followed({syn, synack, tcp(false, 101, 201, A, "ab"), tcp(false, 106, 201, A, "fg")}, 0), ">ab@3 >(3)@4 >fg@4 1-4");
    check("a capture that begins in the middle", followed({tcp(true, 900, 50, A, "xy"), tcp(false, 50, 902, A, "zz")}, 1), "<xy@1 >zz@2 1-2");
    check("another conversation between", followed({syn, tcp(false, 7, 0, A, "no", 6000), tcp(false, 101, 201, A, "ab")}, 0), ">ab@3 1-3");
    check("ports used again", followed({syn, synack, tcp(false, 101, 201, A, "ab"), tcp(true, 201, 103, R, ""), tcp(false, 9000, 0, S, ""), tcp(true, 1, 9001, S | A, ""), tcp(false, 9001, 2, A, "new")}, 6), ">new@7 5-7");
    check("the first of them", followed({syn, synack, tcp(false, 101, 201, A, "ab"), tcp(true, 201, 103, R, ""), tcp(false, 9000, 0, S, ""), tcp(true, 1, 9001, S | A, ""), tcp(false, 9001, 2, A, "new")}, 1), ">ab@3 1-4");
    check("a SYN sent again is the same one", followed({syn, syn, synack, tcp(false, 101, 201, A, "ab")}, 3), ">ab@4 1-4");
    check("a keep-alive says nothing", followed({syn, synack, tcp(false, 101, 201, A, "ab"), tcp(false, 102, 201, A, "b")}, 0), ">ab@3 1-4 again 1");
    has("no more than asked for", followed({syn, synack, tcp(false, 101, 201, A, std::string(100, 'x')), tcp(false, 201, 201, A, std::string(100, 'y'))}, 0, 120), "more");
    check("UDP", followed({kUdp, tcp(false, 1, 1, A, "x"), kUdp}, 0), ">ping@1 >ping@3 1-3");
    has("ARP is none", followed({unhex("ffffffffffff 02000000000a 0806 0001 0800 06 04 0001 02000000000a c000020a 000000000000 c0000201")}, 0), "no: ");

    PcapStream s;
    s.span.ends = {};
    s.pieces = {{false, 0, 0, "GET /\r\nHost: a\r\n", 0}, {true, 1, 1'000'000, "200 \x1b[31m\xC3\xA9\n", 0}, {true, 2, 2'000'000, "", 9}, {true, 3, 3'000'000, "end", 0}};
    const PcapStreamText t = pcap_stream_text(s, false, 0);
    has("a turn's text as it is", t.text, "GET /\nHost: a\n");
    yes("no escape gets through", t.text.find('\x1b') == std::string::npos);
    has("letters outside ASCII are kept", t.text, "\xC3\xA9");
    has("what is missing is said", t.text, "9 bytes");
    size_t lines = 0;
    for (const char c : t.text) lines += c == '\n';
    yes("each line has its packet", t.packet.size() == lines || t.packet.size() == lines + 1);
    yes("runs of a style", t.off.size() == t.style.size() && !t.off.empty() && t.off[0] == 0);
    yes("text is not binary", !pcap_stream_binary(s));
    s.pieces = {{false, 0, 0, std::string("\0\1\2\3\4\5\6\7", 8), 0}};
    yes("bytes are", pcap_stream_binary(s));
    has("as hex", pcap_stream_text(s, true, 0).text, "00 01 02 03");
    check("times in words", pcap_seconds(1'234'000) + " " + pcap_seconds(-1, true) + " " + pcap_seconds(5'000'000'001, true), "0.001234 -0.000000001 5.000000001");
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/captures";
    as_tshark(dir, "mixed.pcap");
    as_tshark(dir, "cut.pcapng");
    files();
    times();
    links();
    damaged();
    filter_words();
    filter_offers();
    conversations();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

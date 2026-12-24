// A conversation in a capture put together (pcapstream.hpp).
#include "pcapstream.hpp"

#include <algorithm>
#include <cstdio>

#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kMostHeld = 4096;  // segments kept for one that has not come: after as many, it is missing

std::string commas(u64 n) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3; i -= 3) s.insert(i - 3, ",");
    return s;
}
std::string bytes_said(u64 n) { return commas(n) + (n == 1 ? " byte" : " bytes"); }

// One way of a TCP connection, put together.
class Way {
public:
    Way(PcapStream& out, bool back, u64 most) : out_(&out), back_(back), most_(most) {}
    struct Segment {
        u32 seq = 0;
        u32 whole = 0;  // its length on the wire (bytes may be fewer)
        std::string bytes;
        u64 packet = 0;
        i64 ns = 0;
    };

    void begin(u32 seq) {
        if (!started_) started_ = true, next_ = seq;
    }
    void take(Segment s) {
        if (!s.whole) return;
        begin(s.seq);
        if (ahead(s.seq) > 0) {
            held_.push_back(std::move(s));
            if (held_.size() > kMostHeld) skip();
            return;
        }
        put(std::move(s));
        drain();
    }
    void finish(u32 seq) {
        if (started_ && seq == next_) ++next_;
    }
    // The other end has had everything up to `ack`: what is not here by now
    // was not captured.
    void acknowledged(u32 ack) {
        while (!held_.empty() && ahead(ack) > 0 && ahead(earliest()->seq) <= ahead(ack)) skip();
    }
    // The gap before the earliest segment kept is said, and gone over.
    void skip() {
        const auto s = earliest();
        if (const i32 gap = ahead(s->seq); gap > 0) {
            piece(s->packet, s->ns, {}, static_cast<u64>(gap));
            next_ = s->seq;
        }
        drain();
    }
    bool waiting() const { return !held_.empty(); }
    u64 waiting_from() { return earliest()->packet; }

private:
    i32 ahead(u32 seq) const { return static_cast<i32>(seq - next_); }  // (sequence numbers go round)
    std::vector<Segment>::iterator earliest() {
        return std::ranges::min_element(held_, {}, [&](const Segment& s) { return ahead(s.seq); });
    }
    void drain() {
        while (!held_.empty()) {
            const auto s = earliest();
            if (ahead(s->seq) > 0) return;
            Segment now = std::move(*s);
            held_.erase(s);
            put(std::move(now));
        }
    }
    // A segment that starts at next_ or before it.
    void put(Segment s) {
        const u32 had = static_cast<u32>(-ahead(s.seq));
        out_->again += std::min(had, s.whole);
        if (had >= s.whole) return;
        s.bytes.erase(0, had);
        s.whole -= had;
        next_ += s.whole;
        const u64 lost = s.whole - std::min<u64>(s.whole, s.bytes.size());
        if (!s.bytes.empty()) piece(s.packet, s.ns, std::move(s.bytes), 0);
        if (lost) piece(s.packet, s.ns, {}, lost);
    }
    void piece(u64 packet, i64 ns, std::string bytes, u64 missing) {
        if (out_->there + out_->back + bytes.size() > most_) return void(out_->more = true);
        (back_ ? out_->back : out_->there) += bytes.size();
        out_->pieces.push_back({back_, packet, ns, std::move(bytes), missing});
    }

    PcapStream* out_;
    bool back_;
    u64 most_;
    bool started_ = false;
    u32 next_ = 0;
    std::vector<Segment> held_;
};

PcapEnds turned(PcapEnds e) {
    std::swap(e.a, e.b), std::swap(e.aport, e.bport);
    return e;
}

}  // namespace

int PcapEnds::same(const PcapEnds& o) const {
    if (!protocol || protocol != o.protocol || addr_len != o.addr_len) return 0;
    if (aport == o.aport && bport == o.bport && a == o.a && b == o.b) return 1;
    return aport == o.bport && bport == o.aport && a == o.b && b == o.a ? 2 : 0;
}

std::string PcapEnds::text(bool second) const {
    const std::array<char, 16>& x = second ? b : a;
    const std::string at = pcap_address(std::string_view(x.data(), x.size()), 0, addr_len);
    return (addr_len == 16 ? "[" + at + "]" : at) + ":" + std::to_string(second ? bport : aport);
}

PcapEnds pcap_ends(const PcapLayers& l, std::string_view bytes) {
    PcapEnds e;
    if ((l.transport != 6 && l.transport != 17) || (l.addr_len != 4 && l.addr_len != 16)) return e;
    e.protocol = l.transport, e.addr_len = l.addr_len, e.aport = l.sport, e.bport = l.dport;
    std::ranges::copy(bytes.substr(l.src, l.addr_len), e.a.begin());
    std::ranges::copy(bytes.substr(l.dst, l.addr_len), e.b.begin());
    return e;
}

bool pcap_follow(const PcapFile& f, u64 packet, u64 most, std::stop_token stop, PcapStream* out, std::string* why) {
    why->clear();
    *out = {};
    PcapWindow w(4 << 20);
    PcapPacket p;
    PcapLayers l;
    if (!f.packet(packet, w, &p)) return *why = "There is no packet " + commas(packet + 1), false;
    pcap_dissect(p.link, p.bytes, p.len, false, &l);
    const PcapEnds of = pcap_ends(l, p.bytes);
    if (!of.protocol) return *why = "Packet " + commas(packet + 1) + " is of no TCP or UDP conversation", false;

    Way there(*out, false, most), back(*out, true, most);
    bool any = false, known[2] = {};  // (known: the number an end started at)
    u32 began[2] = {};
    const u64 n = f.count();
    for (u64 i = 0; i < n; ++i) {
        if (i % 1024 == 0 && stop.stop_requested()) return false;
        if (!f.packet(i, w, &p)) break;
        pcap_dissect(p.link, p.bytes, p.len, false, &l);
        if (l.transport != of.protocol) continue;
        PcapEnds e = pcap_ends(l, p.bytes);
        if (!of.same(e)) continue;
        const bool syn = l.tcp_flags & kTcpSyn, acks = l.tcp_flags & kTcpAck;
        // The same two ports connected anew: another conversation.
        if (any && of.protocol == 6 && syn && !acks) {
            const int way = out->span.ends.same(e) == 1 ? 0 : 1;
            if (!known[way] || began[way] != l.seq) {
                if (i > packet) break;
                *out = {};
                there = Way(*out, false, most), back = Way(*out, true, most);
                any = known[0] = known[1] = false;
            }
        }
        if (!any) {
            // Who began it: who sent the SYN; in one already going, who has
            // the port that is not a server's.
            const bool other = of.protocol == 6 && syn ? acks : l.sport < 1024 && l.dport >= 1024;
            out->span.ends = other ? turned(e) : e;
            out->span.first = i;
            any = true;
        }
        out->span.last = i;
        ++out->packets;
        const bool from_b = out->span.ends.same(e) == 2;
        if (syn && !known[from_b]) known[from_b] = true, began[from_b] = l.seq;
        if (!most) continue;
        const std::string_view data = p.bytes.substr(std::min<size_t>(p.bytes.size(), l.payload), l.payload_len);
        if (of.protocol == 17) {
            const u64 lost = l.payload_whole - std::min(l.payload_whole, l.payload_len);
            if (out->there + out->back + data.size() > most) {
                out->more = true;
                continue;
            }
            (from_b ? out->back : out->there) += data.size();
            out->pieces.push_back({from_b, i, p.ns, std::string(data), 0});
            if (lost) out->pieces.push_back({from_b, i, p.ns, {}, lost});
            continue;
        }
        Way &mine = from_b ? back : there, &other = from_b ? there : back;
        const u32 seq = l.seq + (syn ? 1 : 0);
        if (acks) other.acknowledged(l.ack);
        if (syn) mine.begin(seq);
        mine.take({seq, l.payload_whole, std::string(data), i, p.ns});
        if (l.tcp_flags & kTcpFin) mine.finish(seq + l.payload_whole);
    }
    // What still waits for bytes that never came, the earlier end first.
    while (there.waiting() || back.waiting()) {
        const bool b = back.waiting() && (!there.waiting() || back.waiting_from() < there.waiting_from());
        (b ? back : there).skip();
    }
    return true;
}

std::string pcap_seconds(i64 ns, bool fine) {
    char t[48];
    const u64 v = ns < 0 ? 0 - static_cast<u64>(ns) : static_cast<u64>(ns);
    std::snprintf(t, sizeof t, "%s%llu.%0*llu", ns < 0 ? "-" : "", static_cast<unsigned long long>(v / 1'000'000'000), fine ? 9 : 6, static_cast<unsigned long long>(v % 1'000'000'000 / (fine ? 1 : 1000)));
    return t;
}

bool pcap_stream_binary(const PcapStream& s) {
    u64 odd = 0, seen = 0;
    for (const PcapStream::Piece& p : s.pieces) {
        for (size_t i = 0; i < p.bytes.size() && seen < 65536; ++seen) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(p.bytes.data()) + i, p.bytes.size() - i);
            const u8 c = static_cast<u8>(p.bytes[i]);
            odd += (c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c == 0x7F || (d.cp == 0xFFFD && d.len == 1);
            i += d.len;
        }
    }
    return odd * 10 > seen;
}

namespace {

struct Writer {
    PcapStreamText out;
    u64 packet = ~0ull;
    void style(u8 s) {
        if (!out.style.empty() && out.style.back() == s) return;
        out.off.push_back(static_cast<u32>(out.text.size())), out.style.push_back(s);
    }
    void end() {
        out.text += '\n';
        out.packet.push_back(packet);
    }
    void line(std::string_view s, u8 st) {
        style(st);
        out.text += s;
        end();
    }
};

}  // namespace

PcapStreamText pcap_stream_text(const PcapStream& s, bool hex, i64 start) {
    Writer w;
    constexpr const char* kHex = "0123456789abcdef";
    const PcapEnds& e = s.span.ends;
    std::string head = std::string(e.protocol == 6 ? "TCP" : "UDP") + " between " + e.text(false) + " and " + e.text(true) + ": " + commas(s.packets) + (s.packets == 1 ? " packet, " : " packets, ") +
                       bytes_said(s.there) + " there, " + bytes_said(s.back) + " back";
    if (s.again) head += ", " + bytes_said(s.again) + " sent more than once";
    w.line(head, 4);
    if (s.pieces.empty()) w.line("Neither end sent any data.", 4);
    u64 at[2] = {};
    for (size_t i = 0; i < s.pieces.size();) {
        // A turn: all one end says until the other does. (UDP: each datagram.)
        const bool back = s.pieces[i].back;
        size_t j = i + 1;
        while (e.protocol == 6 && j < s.pieces.size() && s.pieces[j].back == back) ++j;
        if (e.protocol == 17 && j < s.pieces.size() && s.pieces[j].packet == s.pieces[i].packet) ++j;
        w.packet = ~0ull;
        w.line("", 4);
        w.packet = s.pieces[i].packet;
        w.line("\xE2\x94\x80\xE2\x94\x80 " + e.text(back) + ", packet " + commas(s.pieces[i].packet + 1) + ", " + pcap_seconds(s.pieces[i].ns - start) + " s", 4);
        const u8 ink = back ? 3 : 0;
        while (i < j) {
            if (s.pieces[i].missing) {
                w.packet = s.pieces[i].packet;
                w.line("[" + bytes_said(s.pieces[i].missing) + (s.pieces[i].missing == 1 ? " is" : " are") + " not in the capture]", 4);
                at[back] += s.pieces[i++].missing;
                continue;
            }
            // The bytes up to a gap, together: a character or a line may be of two packets.
            std::string run;
            std::vector<std::pair<size_t, u64>> from;
            for (; i < j && !s.pieces[i].missing; ++i) from.push_back({run.size(), s.pieces[i].packet}), run += s.pieces[i].bytes;
            size_t of = 0;
            const auto packet_at = [&](size_t k) {
                while (of + 1 < from.size() && from[of + 1].first <= k) ++of;
                w.packet = from[of].second;
            };
            w.style(ink);
            if (hex) {
                for (size_t k = 0; k < run.size(); k += 16) {
                    packet_at(k);
                    char o[24];
                    std::snprintf(o, sizeof o, "%08llx ", static_cast<unsigned long long>(at[back] + k));
                    std::string l = o, chars;
                    for (size_t c = 0; c < 16; ++c) {
                        if (c == 8) l += ' ';
                        if (k + c >= run.size()) {
                            l += "   ";
                            continue;
                        }
                        const u8 b = static_cast<u8>(run[k + c]);
                        l += ' ', l += kHex[b >> 4], l += kHex[b & 15];
                        chars += b >= 0x20 && b < 0x7F ? static_cast<char>(b) : '.';
                    }
                    w.out.text += l + "  " + chars;
                    w.end();
                }
            } else {
                packet_at(0);
                for (size_t k = 0; k < run.size();) {
                    const u8 c = static_cast<u8>(run[k]);
                    if (c == '\r' && k + 1 < run.size() && run[k + 1] == '\n') {
                        ++k;
                        continue;
                    }
                    if (c == '\n') {
                        w.end();
                        packet_at(++k);
                        continue;
                    }
                    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(run.data()) + k, run.size() - k);
                    if ((c < 0x20 && c != '\t') || c == 0x7F || (d.cp == 0xFFFD && d.len == 1)) {
                        w.out.text += "\\x", w.out.text += kHex[c >> 4], w.out.text += kHex[c & 15];
                        ++k;
                    } else {
                        w.out.text.append(run, k, d.len);
                        k += d.len;
                    }
                }
                if (!w.out.text.ends_with('\n')) w.end();
            }
            at[back] += run.size();
        }
    }
    w.packet = ~0ull;
    if (s.more) w.line("The rest is left out: only the first " + bytes_said(s.there + s.back) + " are shown.", 4);
    return w.out;
}

}  // namespace blit

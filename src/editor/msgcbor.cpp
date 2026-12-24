// CBOR (RFC 8949) as a tree (msgtree.hpp): each item, a map's pairs by
// their keys, tags said in words where they are registered ones, the CBOR
// inside a byte string where its tag says that there is some. (cbor.hpp is
// the small reader that talks to devices; it keeps no places.)
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "msgtree.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 200;

// What IANA's registry calls a tag, those met in files and on the wire.
struct Tag {
    u64 number;
    std::string_view name;
};
constexpr Tag kTags[] = {
    {0, "date and time"}, {1, "seconds since 1970"}, {2, "big number"}, {3, "negative big number"}, {4, "decimal fraction"}, {5, "big float"},
    {16, "COSE encrypted, one recipient"}, {17, "COSE MAC, one recipient"}, {18, "COSE signed, one signer"}, {19, "COSE counter signature"}, {21, "for base64url"}, {22, "for base64"}, {23, "for base16"},
    {24, "CBOR inside"}, {25, "string reference"}, {28, "shared value"}, {29, "reference to a shared value"}, {30, "rational"}, {32, "URI"}, {33, "base64url"}, {34, "base64"}, {35, "regular expression"},
    {36, "MIME message"}, {37, "UUID"}, {40, "array of rows and columns"}, {41, "array of one type"}, {42, "content identifier"}, {52, "IPv4 address"}, {54, "IPv6 address"}, {55, "SCITT receipt"}, {61, "CBOR web token"}, {63, "CBOR sequence inside"},
    {96, "COSE encrypted"}, {97, "COSE MAC"}, {98, "COSE signed"}, {100, "days since 1970"}, {103, "location"}, {256, "string references inside"}, {258, "set"}, {259, "map"}, {260, "network address"}, {261, "network prefix"},
    {1001, "extended time"}, {1002, "duration"}, {1003, "period"}, {1004, "date"}, {55799, "CBOR"}, {55800, "CBOR sequence"},
};

double half(u32 h) {
    const int e = static_cast<int>(h >> 10 & 31);
    const double m = static_cast<double>(h & 1023);
    const double v = e == 0 ? std::ldexp(m, -24) : e == 31 ? (m == 0 ? HUGE_VAL : NAN) : std::ldexp(m + 1024, e - 25);
    return h & 0x8000 ? -v : v;
}

// The number big-endian bytes write, in decimal ("" past 128 of them).
std::string decimal(std::string_view bytes) {
    if (bytes.size() > 128) return {};
    std::vector<u32> parts{0};  // (nine digits each, the lowest first)
    for (const char c : bytes) {
        u64 carry = static_cast<u8>(c);
        for (u32& p : parts) {
            carry += static_cast<u64>(p) << 8;
            p = static_cast<u32>(carry % 1'000'000'000);
            carry /= 1'000'000'000;
        }
        if (carry) parts.push_back(static_cast<u32>(carry));
    }
    std::string s = std::to_string(parts.back());
    for (size_t i = parts.size() - 1; i-- > 0;) {
        const std::string d = std::to_string(parts[i]);
        s += std::string(9 - d.size(), '0') + d;
    }
    return s;
}

// -1 less a number written in decimal.
std::string minus_one_less(std::string s) {
    for (size_t i = s.size(); i-- > 0;) {
        if (s[i] != '9') return ++s[i], "-" + s;
        s[i] = '0';
    }
    return "-1" + s;
}

// A head: its major type, what follows it, its number (or that its length is not said).
struct Head {
    u8 major = 0, info = 0;
    u64 n = 0;
    bool open = false;  // (31: ended by a break)
};
// 1 read (*at moved past it), 0 the bytes end in it, -1 there is none such.
int head_of(std::string_view b, u64* at, u64 end, Head* h) {
    if (*at >= end) return 0;
    const u8 c = static_cast<u8>(b[*at]);
    h->major = c >> 5, h->info = c & 31, h->open = false;
    if (h->info < 24) return h->n = h->info, ++*at, 1;
    if (h->info == 31) return h->n = 0, h->open = true, ++*at, h->major == 0 || h->major == 1 || h->major == 6 ? -1 : 1;
    if (h->info > 27) return -1;
    const u32 more = 1u << (h->info - 24);
    if (end - *at - 1 < more) return 0;
    h->n = 0;
    for (u32 i = 0; i < more; ++i) h->n = h->n << 8 | static_cast<u8>(b[*at + 1 + i]);
    *at += 1 + more;
    return 1;
}

struct CborTree {
    const MsgAsk& ask;
    MsgTree& t;
    std::stop_token stop;
    std::string_view b;
    u32 fault_node = 0;
    u64 fault_at = 0;
    std::string fault;

    bool fail(u32 node, u64 at, std::string text) {
        fault_node = node, fault_at = at, fault = std::move(text);
        return false;
    }
    void reached(u64 at) { t.to = std::max(t.to, at); }
    u8 chosen(u64 at, u8 otherwise) const {
        const auto it = ask.chosen.find(at);
        return it != ask.chosen.end() && it->second < msg_readings(kReadCbor).size() ? it->second : otherwise;
    }
    static void add_type(MsgNode& n, const std::string& more) { n.type += (n.type.empty() ? "" : ", ") + more; }

    // An item at *at, in a node that is made for it (its key's bytes, if it has one, come first).
    bool item(u32 node, u64* at, u64 end, int deep) {
        const u64 from = t[node].at;
        const u64 start = *at;
        auto len = [&] { t[node].len = *at - from; };
        if (deep > kDeepest) return fail(node, start, "nested deeper than " + std::to_string(kDeepest));
        // Its tags.
        std::vector<u64> tags;
        Head h;
        for (;;) {
            const u64 here = *at;
            const int r = head_of(b, at, end, &h);
            if (r <= 0 || (h.major == 7 && h.open)) {
                t[node].len = std::max<u64>((r == 0 ? end : here + 1) - from, 1);
                return fail(node, here, r == 0 ? (here >= end ? "cut short: an item is missing" : "cut short: the bytes end in an item's head")
                                        : r > 0 ? "a break where an item belongs" : "no item: there is no head " + msg_bytes(b.substr(here, 1)));
            }
            if (h.major != 6) break;
            tags.push_back(h.n);
            if (tags.size() > 32) return len(), fail(node, start, "more than 32 tags on one item");
        }
        for (const u64 g : tags) {
            const auto known = std::ranges::find(kTags, g, &Tag::number);
            add_type(t[node], "tag " + std::to_string(g) + (known == std::end(kTags) ? "" : " (" + std::string(known->name) + ")"));
        }
        const u64 tag = tags.empty() ? ~0ull : tags.back();
        t[node].head = static_cast<u32>(*at - from);
        len();
        MsgNode& x = t[node];
        switch (h.major) {
            case 0:
            case 1:
                x.value = h.major == 0 ? std::to_string(h.n) : h.n == ~0ull ? "-18446744073709551616" : "-" + std::to_string(h.n + 1);
                add_type(x, h.major == 0 ? "unsigned" : "negative");
                if (tag == 1 && h.n < 1ull << 40)
                    if (const std::string when = msg_time(h.major == 0 ? static_cast<i64>(h.n) : -1 - static_cast<i64>(h.n)); !when.empty()) x.type = when + ", " + x.type;
                if (tag == 100 && h.n < 1u << 24)
                    if (const std::string when = msg_time((h.major == 0 ? static_cast<i64>(h.n) : -1 - static_cast<i64>(h.n)) * 86400); !when.empty()) x.type = when.substr(0, 10) + ", " + x.type;
                break;
            case 2:
            case 3: return text(node, at, end, h, tag, deep);
            case 4:
            case 5: return group(node, at, end, h, tag, deep);
            default: simple(x, h, tag); break;
        }
        reached(*at);
        return true;
    }

    static void simple(MsgNode& x, const Head& h, u64 tag) {
        if (h.info >= 25) {
            const double v = h.info == 25 ? half(static_cast<u32>(h.n)) : h.info == 26 ? static_cast<double>(std::bit_cast<float>(static_cast<u32>(h.n))) : std::bit_cast<double>(h.n);
            x.value = msg_float(v, h.info == 26);
            add_type(x, h.info == 25 ? "half" : h.info == 26 ? "float" : "double");
            if (tag == 1 && std::abs(v) < 1e12) {
                const double s = std::floor(v);
                if (const std::string when = msg_time(static_cast<i64>(s), static_cast<u32>((v - s) * 1e6) * 1000); !when.empty()) x.type = when + ", " + x.type;
            }
            return;
        }
        const bool known = h.n >= 20 && h.n <= 23;
        x.value = h.n == 20 ? "false" : h.n == 21 ? "true" : h.n == 22 ? "null" : h.n == 23 ? "undefined" : std::to_string(h.n);
        if (!known) add_type(x, "simple value");
    }

    // A byte string or a text, in one piece or in several ended by a break.
    bool text(u32 node, u64* at, u64 end, const Head& h, u64 tag, int deep) {
        const u64 from = t[node].at;
        const bool is_text = h.major == 3;
        std::string joined;
        std::string_view in;
        u64 inside = *at;
        if (!h.open) {
            const u64 there = std::min(h.n, end - *at);
            in = b.substr(*at, there);
            *at += there;
        } else {
            u32 pieces = 0;
            for (;; ++pieces) {
                Head p;
                const u64 here = *at;
                const int r = head_of(b, at, end, &p);
                if (r > 0 && p.major == 7 && p.open) break;
                if (r <= 0 || p.major != h.major || p.open || p.n > end - *at) {
                    t[node].len = (r == 0 || (r > 0 && p.major == h.major && !p.open) ? end : here + 1) - from;
                    show(node, joined, is_text);
                    return fail(node, here, r > 0 && p.major != h.major ? "a piece of a string that is of another type" : r < 0 || p.open ? "no piece of a string" : "cut short: the string does not end");
                }
                joined += b.substr(*at, p.n);
                *at += p.n;
            }
            in = joined;
            inside = ~0ull;  // (its bytes are not together)
            add_type(t[node], "in " + std::to_string(pieces) + (pieces == 1 ? " piece" : " pieces"));
        }
        t[node].len = *at - from;
        const bool cut = !h.open && in.size() < h.n;
        auto done = [&]() {
            if (cut) return fail(node, t[node].at, msg_cut(in.size(), h.n));
            return reached(*at), true;
        };
        if (is_text) {
            show(node, in, true);
            add_type(t[node], "text");
            if (cut) reached(*at);
            return done();
        }
        MsgNode& x = t[node];
        if (tag == 2 || tag == 3) {
            const std::string n = decimal(in);
            x.value = n.empty() ? msg_bytes(in) : tag == 2 ? n : minus_one_less(n);
            x.word = n.empty();
            return done();
        }
        if (tag == 37 && in.size() == 16) {
            std::string s = msg_bytes(in);
            std::erase(s, ' ');
            for (const size_t i : {20, 16, 12, 8}) s.insert(i, "-");
            x.value = std::move(s);
            return done();
        }
        if ((tag == 52 && in.size() == 4) || (tag == 54 && in.size() == 16)) {
            for (size_t i = 0; i < in.size(); i += tag == 52 ? 1 : 2) {
                char part[8];
                if (tag == 52) std::snprintf(part, sizeof part, "%u", static_cast<u8>(in[i]));
                else std::snprintf(part, sizeof part, "%x", static_cast<u32>(static_cast<u8>(in[i])) << 8 | static_cast<u8>(in[i + 1]));
                x.value += (i ? (tag == 52 ? "." : ":") : "") + std::string(part);
            }
            return done();
        }
        x.reads = kReadCbor;
        x.reading = chosen(x.at, (tag == 24 || tag == 63) && inside != ~0ull && !in.empty() ? 2 : 0);
        if (x.reading == 2 && inside == ~0ull) x.reading = 0;
        if (x.reading == 2) {
            x.kind = MsgNode::kList;
            add_type(x, "CBOR in " + std::to_string(in.size()) + " bytes");
            u64 to = inside;
            for (u32 i = 0; to < *at; ++i) {
                if (t.full || stop.stop_requested()) return true;
                const u32 n = t.add(node, "[" + std::to_string(i) + "]", to);
                if (!item(n, &to, *at, deep + 1)) {
                    if (cut) return false;
                    t.bad(fault_node, fault_at, fault);
                    break;
                }
            }
            return done();
        }
        show(node, in, x.reading == 1);
        add_type(t[node], (t[node].reading == 1 ? "text in bytes, " : "bytes, ") + std::to_string(in.size()));
        if (cut) reached(*at);
        return done();
    }
    void show(u32 node, std::string_view in, bool text) {
        t[node].value = text ? msg_text(in) : msg_bytes(in);
        t[node].quoted = text;
        t[node].word = !text;
    }

    // An array or a map, of a count said first or ended by a break.
    bool group(u32 node, u64* at, u64 end, const Head& h, u64 tag, int deep) {
        const bool map = h.major == 5;
        t[node].kind = map ? MsgNode::kMap : MsgNode::kList;
        for (u64 i = 0; h.open || i < h.n; ++i) {
            if (t.full || stop.stop_requested()) return true;
            if (h.open && *at < end && static_cast<u8>(b[*at]) == 0xFF) {
                ++*at;
                break;
            }
            const u64 from = *at;
            if (from >= end) {
                t[node].len = end - t[node].at;
                return fail(node, from, h.open ? "cut short: it does not end" : "cut short: " + std::to_string(i) + " of its " + std::to_string(h.n) + (map ? " pairs" : " items") + " are there");
            }
            const u32 n = t.add(node, map ? std::string() : "[" + std::to_string(i) + "]", from);
            bool good = true;
            if (map) good = pair(n, at, end, deep);
            else good = item(n, at, end, deep + 1);
            t[node].len = *at - t[node].at;
            if (!good) {
                t[node].len = std::max(t[node].len, t[n].at + t[n].len - t[node].at);
                return false;
            }
        }
        t[node].len = *at - t[node].at;
        // A decimal fraction, a big float, a rational: [exponent, mantissa], as one writes it.
        if ((tag == 4 || tag == 5 || tag == 30) && t[node].count == 2) {
            const std::string &a = t[t[node].first].value, &m = t[t[node].last].value;
            if (!a.empty() && !m.empty()) t[node].value = tag == 30 ? a + "/" + m : m + (tag == 4 ? "e" : " \xC2\xB7 2^") + a;
        }
        reached(*at);
        return true;
    }

    // A map's pair: the value, named by its key where that is a text or a
    // number; else the two of them.
    bool pair(u32 n, u64* at, u64 end, int deep) {
        const u64 from = *at;
        u64 key_end = from;
        Head h;
        const u8 c = static_cast<u8>(b[from]);
        const bool plain = (c >> 5) <= 3 && (c & 31) != 31;
        if (plain) {
            const int r = head_of(b, &key_end, end, &h);
            if (r > 0 && (h.major < 2 || h.n <= end - key_end)) {
                const std::string_view in = h.major < 2 ? std::string_view() : b.substr(key_end, h.n);
                if (h.major < 2) {
                    t[n].name = h.major == 0 ? std::to_string(h.n) : h.n == ~0ull ? "-18446744073709551616" : "-" + std::to_string(h.n + 1);
                } else if (h.major == 3 && msg_printable(in) && in.find_first_of("\n\r\t") == std::string_view::npos && in.size() <= 200) {
                    t[n].name = in.empty() ? "\"\"" : std::string(in);
                } else {
                    t[n].name = h.major == 3 ? msg_text(in.substr(0, 200)) : "h'" + msg_bytes(in.substr(0, 32)) + "'";
                }
                key_end += h.major < 2 ? 0 : h.n;
                *at = key_end;
                reached(key_end);
                return item(n, at, end, deep + 1);
            }
        }
        t[n].name = "pair";
        t[n].kind = MsgNode::kMap;
        for (const char* part : {"key", "value"}) {
            const u32 k = t.add(n, part, *at);
            const bool good = item(k, at, end, deep + 2);
            t[n].len = std::max(*at, t[k].at + t[k].len) - from;
            if (!good) return false;
        }
        return true;
    }
};

// An item passed over: 1, 0 the bytes end in it, -1 it is none.
int skip(std::string_view b, u64* at, int deep) {
    if (deep > kDeepest) return -1;
    Head h;
    int r = 0;
    do
        if ((r = head_of(b, at, b.size(), &h)) <= 0) return r;
    while (h.major == 6);
    if (h.major == 7) return h.open || (h.info == 24 && h.n < 32) ? -1 : 1;
    if (h.major < 2) return 1;
    if (!h.open && h.major < 4) return h.n > b.size() - *at ? 0 : (*at += h.n, 1);
    for (u64 i = 0; h.open || i / (h.major == 5 ? 2 : 1) < h.n; ++i) {
        if (*at >= b.size()) return 0;
        if (h.open && static_cast<u8>(b[*at]) == 0xFF) return ++*at, h.major == 5 && i % 2 ? -1 : 1;
        if (h.open && h.major < 4 && static_cast<u8>(b[*at]) >> 5 != h.major) return -1;
        if ((r = skip(b, at, deep + 1)) <= 0) return r;
    }
    return 1;
}

}  // namespace

int msg_cbor_fits(std::string_view b) {
    if (b.starts_with("\xD9\xD9\xF7")) return 100;
    if (b.empty()) return 0;
    const u8 major = static_cast<u8>(b[0]) >> 5;
    if (major < 4 || major == 7) return 0;  // (one number or text says nothing)
    u64 at = 0;
    while (at < b.size())
        if (skip(b, &at, 0) != 1) return 0;
    return b.size() > 2 ? 60 : 20;
}

bool msg_cbor_read(const MsgAsk& ask, MsgTree* out, std::string*, std::stop_token stop) {
    CborTree c{ask, *out, stop, *ask.bytes, 0, 0, {}};
    MsgTree& t = *out;
    // One item, or a sequence of them (RFC 8742).
    u64 at = t.from;
    if (skip(c.b, &at, 0) != 1 || at == t.size) {
        const u32 root = t.add(MsgNode::kNone, "item", t.from);
        at = t.from;
        if (!c.item(root, &at, t.size, 0)) t.stop(c.fault_node, c.fault_at, c.fault);
        return true;
    }
    const u32 root = t.add(MsgNode::kNone, "sequence", t.from);
    t[root].kind = MsgNode::kList;
    at = t.from;
    for (u32 i = 0; at < t.size && !t.full && !stop.stop_requested(); ++i) {
        const u32 n = t.add(root, "[" + std::to_string(i) + "]", at);
        if (!c.item(n, &at, t.size, 0)) {
            t.stop(c.fault_node, c.fault_at, c.fault);
            break;
        }
    }
    t[root].len = t.to - t.from;
    return true;
}

}  // namespace blit

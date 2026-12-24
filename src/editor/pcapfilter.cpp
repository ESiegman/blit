// A capture's filter read and tried on packets (pcapfilter.hpp).
#include "pcapfilter.hpp"

#include <arpa/inet.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kMostNested = 200;

bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == ':' || c == '/' || c == '-'; }

int hex_digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// "0d:0a", "00-1b-21-3c-9d-f8": bytes in hex.
bool hex_pairs(std::string_view s, std::string* out) {
    out->clear();
    for (size_t i = 0; i < s.size(); i += 3) {
        if (i + 2 > s.size() || hex_digit(s[i]) < 0 || hex_digit(s[i + 1]) < 0) return false;
        if (i + 2 < s.size() && s[i + 2] != ':' && s[i + 2] != '-') return false;
        *out += static_cast<char>(hex_digit(s[i]) << 4 | hex_digit(s[i + 1]));
        if (i + 3 == s.size()) return false;  // (a colon with nothing after it)
    }
    return !out->empty();
}

// "10.0.0.1", "10.0.0.0/8", "fe80::/10": its 4 or 16 bytes, and how many of
// its bits count.
bool address(std::string_view s, std::string* out, u8* prefix) {
    const size_t slash = s.find('/');
    const std::string host(s.substr(0, slash));
    char b[16];
    const int size = ::inet_pton(AF_INET, host.c_str(), b) == 1 ? 4 : ::inet_pton(AF_INET6, host.c_str(), b) == 1 ? 16 : 0;
    if (!size) return false;
    out->assign(b, static_cast<size_t>(size));
    *prefix = static_cast<u8>(size * 8);
    if (slash == std::string_view::npos) return true;
    u64 bits = 0;
    const std::string_view d = s.substr(slash + 1);
    if (d.empty() || d.size() > 3) return false;
    for (const char c : d) {
        if (c < '0' || c > '9') return false;
        bits = bits * 10 + static_cast<u64>(c - '0');
    }
    if (bits > *prefix) return false;
    *prefix = static_cast<u8>(bits);
    return true;
}

bool whole_number(std::string_view s, u64* out) {
    const bool hex = s.starts_with("0x") || s.starts_with("0X");
    if (hex) s.remove_prefix(2);
    if (s.empty()) return false;
    u64 v = 0;
    for (const char c : s) {
        const int d = hex ? hex_digit(c) : c >= '0' && c <= '9' ? c - '0' : -1;
        if (d < 0 || v > (~0ull - static_cast<u64>(d)) / (hex ? 16 : 10)) return false;
        v = v * (hex ? 16 : 10) + static_cast<u64>(d);
    }
    return *out = v, true;
}

bool under(std::string_view held, std::string_view want, u32 bits) {
    if (held.size() != want.size()) return false;
    const size_t whole = bits / 8;
    if (held.substr(0, whole) != want.substr(0, whole)) return false;
    if (!(bits % 8)) return true;
    const u8 mask = static_cast<u8>(0xFF00 >> (bits % 8));
    return !((static_cast<u8>(held[whole]) ^ static_cast<u8>(want[whole])) & mask);
}

}  // namespace

const std::vector<PcapPseudo>& pcap_pseudo_fields() {
    static const std::vector<PcapPseudo> k = {
        {"frame.number", "the packet's number"},
        {"frame.len", "its length on the wire"},
        {"frame.cap_len", "how much of it was captured"},
        {"frame.time_relative", "seconds since the capture's first packet"},
        {"frame.interface_id", "the interface it was captured on, from 0"},
        {"frame", "all its bytes (contains)"},
        {"addr", "any address of it: IPv4, IPv6 or hardware"},
        {"stream", "the TCP or UDP conversation of a packet, by the packet's number"},
    };
    return k;
}

struct PcapFilterReader {
    std::string_view s;
    PcapFilter& f;
    std::string* why;
    size_t at = 0;
    int deep = 0;
    using Node = PcapFilter::Node;
    using F = PcapFilter;

    void blanks() {
        while (at < s.size() && kSpace.find(s[at]) != std::string_view::npos) ++at;
    }
    int fail(std::string w) { return *why = std::move(w), -1; }
    int add(Node n) { return f.nodes_.push_back(std::move(n)), static_cast<int>(f.nodes_.size()) - 1; }
    bool sign(std::string_view t) {
        blanks();
        if (!s.substr(at).starts_with(t)) return false;
        return at += t.size(), true;
    }
    std::string_view peek() {
        blanks();
        size_t e = at;
        while (e < s.size() && word_char(s[e])) ++e;
        return s.substr(at, e - at);
    }
    bool word(std::string_view t) {
        if (str_lower(peek()) != t) return false;
        return at += t.size(), true;
    }
    int join(F::Op op, int a, int b) {
        Node n;
        n.op = op, n.a = a, n.b = b;
        return add(std::move(n));
    }

    int any() {
        int a = all();
        while (a >= 0 && (sign("||") || word("or"))) {
            const int b = all();
            a = b < 0 ? -1 : join(F::kOr, a, b);
        }
        return a;
    }
    int all() {
        int a = one();
        while (a >= 0 && (sign("&&") || word("and"))) {
            const int b = one();
            a = b < 0 ? -1 : join(F::kAnd, a, b);
        }
        return a;
    }
    int one() {
        if (++deep > kMostNested) return fail("Too many brackets and nots");
        const int n = inner();
        --deep;
        return n;
    }
    int inner() {
        blanks();
        if (!s.substr(at).starts_with("!=") && (sign("!") || word("not"))) {
            const int a = one();
            return a < 0 ? -1 : join(F::kNot, a, -1);
        }
        if (sign("(")) {
            const int a = any();
            if (a < 0) return -1;
            return sign(")") ? a : fail("A ( with no )");
        }
        return test();
    }

    bool quoted(std::string* out) {
        out->clear();
        if (!sign("\"")) return false;
        for (; at < s.size() && s[at] != '"'; ++at) {
            char c = s[at];
            if (c == '\\' && at + 1 < s.size()) {
                c = s[++at];
                if (c == 'n') c = '\n';
                else if (c == 'r') c = '\r';
                else if (c == 't') c = '\t';
                else if (c == 'x' && at + 2 < s.size() && hex_digit(s[at + 1]) >= 0 && hex_digit(s[at + 2]) >= 0)
                    c = static_cast<char>(hex_digit(s[at + 1]) << 4 | hex_digit(s[at + 2])), at += 2;
            }
            *out += c;
        }
        if (at < s.size()) ++at;  // (left open at the end: closed there)
        return true;
    }

    // What a comparison is with.
    bool op(F::Op* o) {
        struct Said {
            const char* sign;
            const char* word;
            F::Op op;
        };
        static constexpr Said k[] = {{"==", "eq", F::kEq}, {"!=", "ne", F::kNe}, {"<=", "le", F::kLe}, {">=", "ge", F::kGe}, {"<", "lt", F::kLt}, {">", "gt", F::kGt}, {"=", "is", F::kEq}, {"", "contains", F::kContains}};
        for (const Said& x : k)
            if ((*x.sign && sign(x.sign)) || word(x.word)) return *o = x.op, true;
        return false;
    }

    int test() {
        Node n;
        std::string text;
        if (at < s.size() && s[at] == '"') {
            (void)quoted(&text);
            if (text.empty()) return fail("Nothing in the quotes to look for");
            n.op = F::kContains, n.of = F::kAll, n.bytes = std::move(text);
            return add(std::move(n));
        }
        const std::string name = str_lower(peek());
        if (name.empty()) return fail(at < s.size() ? "Not expected here: " + std::string(s.substr(at, 12)) : f.nodes_.empty() ? "Nothing to filter by" : "Something is to come at the end");
        at += name.size();
        n.of = name == "frame.number" ? F::kNumber : name == "frame.len" ? F::kLen : name == "frame.cap_len" ? F::kCaptured : name == "frame.time_relative" ? F::kTime
               : name == "frame.interface_id" ? F::kInterface : name == "frame" ? F::kAll : name == "addr" ? F::kAnyAddress : name == "stream" ? F::kStream : F::kFields;
        if (n.of == F::kFields) {
            n.rows = pcap_fields_named(name);
            if (n.rows.empty()) {
                // An address alone: any of the packet's.
                if (address(name, &n.bytes, &n.prefix) || (hex_pairs(name, &n.bytes) && n.bytes.size() == 6)) {
                    if (n.bytes.size() == 6) n.prefix = 48;
                    n.of = F::kAnyAddress, n.op = F::kEq;
                    return add(std::move(n));
                }
                const std::string like = pcap_field_like(name);
                return fail("No field is called " + name + (like.empty() ? "" : " (" + like + "?)"));
            }
            for (const u16 r : n.rows) f.checks_ = f.checks_ || r == pcap_checksum_wrong();
        }
        const PcapKind kind = n.of == F::kFields ? pcap_field_defs()[n.rows[0]].kind : PcapKind::kDec;
        if (!op(&n.op)) {
            if (n.of != F::kFields) return fail(name + " what? (" + (n.of == F::kAll ? "contains" : "==") + " and a value)");
            n.op = kind == PcapKind::kFlag ? F::kSet : F::kHas;
            return add(std::move(n));
        }
        if (n.op == F::kContains) {
            if (n.of != F::kAll && (n.of != F::kFields || (kind != PcapKind::kBytes && kind != PcapKind::kHead))) return fail(name + " is no run of bytes: contains is for data, frame and whole headers");
            if (!quoted(&n.bytes)) {
                const std::string_view v = peek();
                if (!hex_pairs(v, &n.bytes)) n.bytes = v;
                at += v.size();
            }
            return n.bytes.empty() ? fail(name + " contains what?") : add(std::move(n));
        }
        if (n.of == F::kAll) return fail("frame is compared with contains");
        const std::string v = str_lower(peek());
        if (v.empty()) return fail(name + ": no value to compare with");
        at += v.size();
        const auto not_a = [&](const char* what) { return fail(name + ": " + v + " is not " + what); };
        const bool ordered = n.op != F::kEq && n.op != F::kNe;
        if (n.of == F::kTime) {
            char* end = nullptr;
            n.real = std::strtod(v.c_str(), &end);
            return *end || !std::isfinite(n.real) ? not_a("a number of seconds") : add(std::move(n));
        }
        if (n.of == F::kAnyAddress || kind == PcapKind::kIp4 || kind == PcapKind::kIp6 || kind == PcapKind::kMac) {
            if (ordered) return fail(name + ": addresses are compared with == and !=");
            const bool ip = address(v, &n.bytes, &n.prefix);
            const size_t want = kind == PcapKind::kIp4 ? 4 : kind == PcapKind::kIp6 ? 16 : 6;
            if (!ip) {
                if (v == "broadcast") n.bytes.assign(6, '\xFF');
                else if (!hex_pairs(v, &n.bytes) || n.bytes.size() != 6) return not_a("an address");
                n.prefix = 48;
            }
            if (n.of != F::kAnyAddress && n.bytes.size() != want) return not_a(want == 4 ? "an IPv4 address" : want == 16 ? "an IPv6 address" : "a hardware address (00:1b:21:3c:9d:f8)");
            return add(std::move(n));
        }
        if (kind == PcapKind::kHead || kind == PcapKind::kBytes || kind == PcapKind::kSays) return fail(name + " has no one value: use " + name + " alone" + (kind == PcapKind::kSays ? "" : ", or " + name + " contains"));
        if (!whole_number(v, &n.num)) {
            if (v != "true" && v != "false") return not_a("a number");
            n.num = v == "true";
        }
        if (n.of == F::kStream && (n.op != F::kEq || !n.num)) return fail("stream == and a packet's number");
        return add(std::move(n));
    }
};

std::shared_ptr<PcapFilter> PcapFilter::read(std::string_view typed, std::string* why) {
    auto f = std::make_shared<PcapFilter>();
    PcapFilterReader r{typed, *f, why};
    f->root_ = r.any();
    if (f->root_ < 0) return nullptr;
    r.blanks();
    if (r.at < typed.size()) return *why = "Not expected here: " + std::string(typed.substr(r.at, 24)) + " (join tests with && or ||)", nullptr;
    return f;
}

bool PcapFilter::follows() const { return std::ranges::any_of(nodes_, [](const Node& n) { return n.of == kStream; }); }

bool PcapFilter::ready(const PcapFile& file, std::stop_token stop, std::string* why) {
    for (Node& n : nodes_) {
        if (n.of != kStream) continue;
        PcapStream s;
        if (!pcap_follow(file, n.num - 1, 0, stop, &s, why)) return false;
        n.stream = s.span;
    }
    // (That alone, or with others that must hold too: nothing outside it can pass.)
    first_ = 0, last_ = ~0ull;
    std::vector<int> must = {root_};
    while (!must.empty()) {
        const Node& n = nodes_[static_cast<size_t>(must.back())];
        must.pop_back();
        if (n.op == kAnd) must.push_back(n.a), must.push_back(n.b);
        else if (n.of == kStream && n.op == kEq) first_ = std::max(first_, n.stream.first), last_ = std::min(last_, n.stream.last);
    }
    return true;
}

namespace {

template <typename T>
bool compared(int order, T a, T b) {  // (order: 0 ==, 1 !=, 2 <, 3 <=, 4 >, 5 >=)
    switch (order) {
        case 0: return a == b;
        case 1: return a != b;
        case 2: return a < b;
        case 3: return a <= b;
        case 4: return a > b;
        default: return a >= b;
    }
}

}  // namespace

bool PcapFilter::pass(u64 number, const PcapPacket& p, const PcapLayers& l, i64 start) const { return test(root_, number, p, l, start); }

bool PcapFilter::test(int node, u64 number, const PcapPacket& p, const PcapLayers& l, i64 start) const {
    const Node& n = nodes_[static_cast<size_t>(node)];
    if (n.op == kAnd) return test(n.a, number, p, l, start) && test(n.b, number, p, l, start);
    if (n.op == kOr) return test(n.a, number, p, l, start) || test(n.b, number, p, l, start);
    if (n.op == kNot) return !test(n.a, number, p, l, start);
    const int order = n.op - kEq;
    switch (n.of) {
        case kNumber: return compared(order, number + 1, n.num);
        case kLen: return compared<u64>(order, p.len, n.num);
        case kCaptured: return compared<u64>(order, p.bytes.size(), n.num);
        case kInterface: return compared<u64>(order, p.interface, n.num);
        case kTime: return p.timed && compared(order, static_cast<double>(p.ns - start) / 1e9, n.real);
        case kAll: return p.bytes.find(n.bytes) != std::string_view::npos;
        case kStream: return number >= n.stream.first && number <= n.stream.last && n.stream.ends.same(pcap_ends(l, p.bytes));
        default: break;
    }
    // (A field a packet has more than once, or one name for several: any of
    // them, but for !=, which all of them must be.)
    bool has = false;
    const std::span<const PcapFieldDef> defs = pcap_field_defs();
    for (const PcapField& f : l.fields) {
        const PcapKind kind = defs[f.def].kind;
        if (n.of == kAnyAddress) {
            const size_t size = kind == PcapKind::kIp4 ? 4 : kind == PcapKind::kIp6 ? 16 : kind == PcapKind::kMac ? 6 : 0;
            if (!size || size != n.bytes.size()) continue;
        } else if (std::ranges::find(n.rows, f.def) == n.rows.end()) {
            continue;
        }
        bool yes = false;
        switch (n.op) {
            case kHas: return true;
            case kSet: yes = f.num != 0; break;
            case kContains: {
                // (A header alone; the data, whole.)
                const std::string_view b = p.bytes.substr(std::min<size_t>(f.at, p.bytes.size()), f.len);
                yes = b.find(n.bytes) != std::string_view::npos;
                break;
            }
            default:
                if (!n.bytes.empty()) {
                    const std::string_view b = p.bytes.substr(std::min<size_t>(f.at, p.bytes.size()), n.bytes.size());
                    yes = under(b, n.bytes, n.prefix) == (n.op == kEq);
                } else {
                    yes = compared(order, f.num, n.num);
                }
        }
        if (n.op == kNe) {
            if (!yes) return false;
            has = true;
        } else if (yes) {
            return true;
        }
    }
    return has;
}

}  // namespace blit

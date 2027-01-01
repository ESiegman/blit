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

// The packets' fields as a filter names them.
class PcapNames final : public FilterNames {
public:
    explicit PcapNames(PcapFilter& f) : f_(f) {}
    bool any_name() const override { return false; }
    bool escapes() const override { return true; }
    bool known(std::string_view name) override {
        const std::string n = str_lower(name);
        return pseudo(n) != F::kFields || !pcap_fields_named(n).empty();
    }

    int alone(FilterTest* t, std::string* why) override {
        Asked a;
        const std::string word = str_lower(t->value);
        a.of = pseudo(word);
        if (a.of != F::kFields) return *why = word + " what? (" + (a.of == F::kAll ? "contains" : "==") + " and a value)", -1;
        a.rows = pcap_fields_named(word);
        if (!a.rows.empty()) {
            t->op = FilterTest::kHas, t->name = word;
        } else if (address(word, &a.bytes, &a.prefix) || (hex_pairs(word, &a.bytes) && a.bytes.size() == 6)) {  // (any of the packet's)
            if (a.bytes.size() == 6) a.prefix = 48;
            a.of = F::kAnyAddress, t->op = FilterTest::kEq, t->name = "addr";
        } else if (word.find('.') != std::string::npos && !pcap_field_like(word).empty()) {  // (a name misspelt, not a word)
            return none(word, why), -1;
        } else {
            return 0;
        }
        return put(t, std::move(a)), 1;
    }

    bool field(FilterTest* t, std::string* why) override {
        Asked a;
        const std::string name = str_lower(t->name), v = str_lower(t->value);
        a.of = pseudo(name);
        if (a.of == F::kFields && (a.rows = pcap_fields_named(name)).empty()) return none(name, why);
        const PcapKind kind = a.of == F::kFields ? pcap_field_defs()[a.rows[0]].kind : PcapKind::kDec;
        const auto fail = [&](const std::string& w) { return *why = name + w, false; };
        const auto not_a = [&](const char* what) { return fail(": " + v + " is not " + what); };
        const bool ordered = t->op != FilterTest::kEq;
        if (t->op == FilterTest::kContains || t->op == FilterTest::kMatch || t->op == FilterTest::kNull) {
            if (a.of == F::kStream || a.of == F::kAnyAddress) return fail(" is compared with ==");
            if (kind == PcapKind::kSays && t->op != FilterTest::kNull) return fail(" has no value: use " + name + " alone");
            // (Bytes in hex are those bytes; text, in either case.)
            if (t->op == FilterTest::kContains && !t->quoted && !hex_pairs(t->value, &a.bytes)) a.bytes.clear();
            return put(t, std::move(a)), true;
        }
        if (a.of == F::kAll) return fail(" is compared with contains");
        if (a.of == F::kTime) {
            char* end = nullptr;
            a.real = std::strtod(v.c_str(), &end);
            return v.empty() || *end || !std::isfinite(a.real) ? not_a("a number of seconds") : (put(t, std::move(a)), true);
        }
        if (a.of == F::kAnyAddress || kind == PcapKind::kIp4 || kind == PcapKind::kIp6 || kind == PcapKind::kMac) {
            if (ordered) return fail(": addresses are compared with == and !=");
            const bool ip = address(v, &a.bytes, &a.prefix);
            const size_t want = kind == PcapKind::kIp4 ? 4 : kind == PcapKind::kIp6 ? 16 : 6;
            if (!ip) {
                if (v == "broadcast") a.bytes.assign(6, '\xFF');
                else if (!hex_pairs(v, &a.bytes) || a.bytes.size() != 6) return not_a("an address");
                a.prefix = 48;
            }
            if (a.of != F::kAnyAddress && a.bytes.size() != want) return not_a(want == 4 ? "an IPv4 address" : want == 16 ? "an IPv6 address" : "a hardware address (00:1b:21:3c:9d:f8)");
            return put(t, std::move(a)), true;
        }
        if (kind == PcapKind::kHead || kind == PcapKind::kBytes || kind == PcapKind::kSays) return fail(" has no one value: use " + name + " alone" + (kind == PcapKind::kSays ? "" : ", or " + name + " contains"));
        if (!whole_number(v, &a.num)) {
            if (v != "true" && v != "false") return not_a("a number");
            a.num = v == "true";
        }
        if (a.of == F::kStream && (ordered || !a.num)) return *why = "stream == and a packet's number", false;
        return put(t, std::move(a)), true;
    }

private:
    using F = PcapFilter;
    using Asked = PcapFilter::Asked;
    static F::Of pseudo(std::string_view name) {
        return name == "frame.number" ? F::kNumber : name == "frame.len" ? F::kLen : name == "frame.cap_len" ? F::kCaptured : name == "frame.time_relative" ? F::kTime
               : name == "frame.interface_id" ? F::kInterface : name == "frame" ? F::kAll : name == "addr" ? F::kAnyAddress : name == "stream" ? F::kStream : F::kFields;
    }
    static bool none(const std::string& name, std::string* why) {
        const std::string like = pcap_field_like(name);
        return *why = "No field is called " + name + (like.empty() ? "" : " (" + like + "?)"), false;
    }
    void put(FilterTest* t, Asked a) {
        f_.checks_ = f_.checks_ || std::ranges::contains(a.rows, pcap_checksum_wrong());
        t->field = static_cast<u32>(f_.asked_.size());
        f_.asked_.push_back(std::move(a));
    }
    PcapFilter& f_;
};

std::shared_ptr<PcapFilter> PcapFilter::read(std::string_view typed, std::string* why) {
    auto f = std::make_shared<PcapFilter>();
    PcapNames names(*f);
    if (!FieldFilter::read(typed, names, &f->filter_, why)) return nullptr;
    if (f->filter_.empty()) return *why = "Nothing to filter by", nullptr;
    return f;
}

bool PcapFilter::follows() const { return std::ranges::any_of(asked_, [](const Asked& a) { return a.of == kStream; }); }

bool PcapFilter::ready(const PcapFile& file, std::stop_token stop, std::string* why) {
    for (Asked& a : asked_) {
        if (a.of != kStream) continue;
        PcapStream s;
        if (!pcap_follow(file, a.num - 1, 0, stop, &s, why)) return false;
        a.stream = s.span;
    }
    // (That alone, or with others that must hold too: nothing outside it can pass.)
    first_ = 0, last_ = ~0ull;
    std::vector<int> must = {filter_.root()};
    while (!must.empty()) {
        const FieldFilter::Node& n = filter_.nodes()[static_cast<size_t>(must.back())];
        must.pop_back();
        if (n.op == FieldFilter::kAnd) must.push_back(n.a), must.push_back(n.b);
        if (n.op != FieldFilter::kTest) continue;
        const FilterTest& t = filter_.tests()[static_cast<size_t>(n.a)];
        if (t.op == FilterTest::kText) continue;
        if (const Asked& a = asked_[t.field]; a.of == kStream && t.op == FilterTest::kEq) first_ = std::max(first_, a.stream.first), last_ = std::min(last_, a.stream.last);
    }
    return true;
}

bool PcapFilter::pass(u64 number, const PcapPacket& p, const PcapLayers& l, i64 start) const {
    return filter_.pass([&](const FilterTest& t) { return holds(t, number, p, l, start); });
}

bool PcapFilter::holds(const FilterTest& t, u64 number, const PcapPacket& p, const PcapLayers& l, i64 start) const {
    using T = FilterTest;
    if (t.op == T::kText) return t.in(p.bytes);
    const Asked& a = asked_[t.field];
    // What a pattern or `contains` looks in: bytes as they are, any other value as it is written.
    const auto looked = [&](std::string_view in) { return t.op == T::kMatch ? t.rx->search(in) : a.bytes.empty() ? t.in(in) : in.find(a.bytes) != std::string_view::npos; };
    const bool looks = t.op == T::kMatch || t.op == T::kContains;
    const auto number_is = [&](u64 v) { return looks ? looked(std::to_string(v)) : t.op != T::kNull && t.holds_order(v < a.num ? -1 : v > a.num); };
    switch (a.of) {
        case kNumber: return number_is(number + 1);
        case kLen: return number_is(p.len);
        case kCaptured: return number_is(p.bytes.size());
        case kInterface: return number_is(p.interface);
        case kTime: {
            if (!p.timed || t.op == T::kNull) return !p.timed && t.op == T::kNull;
            const double s = static_cast<double>(p.ns - start) / 1e9;
            return looks ? looked(std::to_string(s)) : t.holds_order(s < a.real ? -1 : s > a.real);
        }
        case kAll: return t.op != T::kNull && looked(p.bytes);
        case kStream: return number >= a.stream.first && number <= a.stream.last && a.stream.ends.same(pcap_ends(l, p.bytes));
        default: break;
    }
    // (A field a packet has more than once, or one name for several: any of them.)
    const std::span<const PcapFieldDef> defs = pcap_field_defs();
    for (const PcapField& f : l.fields) {
        const PcapKind kind = defs[f.def].kind;
        if (a.of == kAnyAddress) {
            const size_t size = kind == PcapKind::kIp4 ? 4 : kind == PcapKind::kIp6 ? 16 : kind == PcapKind::kMac ? 6 : 0;
            if (!size || size != a.bytes.size()) continue;
        } else if (std::ranges::find(a.rows, f.def) == a.rows.end()) {
            continue;
        }
        const std::string_view from = p.bytes.substr(std::min<size_t>(f.at, p.bytes.size()));
        bool yes = false;
        if (t.op == T::kNull) return false;
        if (t.op == T::kHas) yes = kind != PcapKind::kFlag || f.num;
        else if (looks && (kind == PcapKind::kBytes || kind == PcapKind::kHead)) yes = looked(from.substr(0, f.len));  // (a header alone; the data, whole)
        else if (looks) yes = looked(pcap_field_value(f, p.bytes));
        else if (!a.bytes.empty()) yes = under(from.substr(0, a.bytes.size()), a.bytes, a.prefix);
        else yes = t.holds_order(f.num < a.num ? -1 : f.num > a.num);
        if (yes) return true;
    }
    return t.holds_without();
}

}  // namespace blit

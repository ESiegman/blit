// MessagePack as a tree (msgtree.hpp): each value, a map's pairs by their
// keys, its extension types with their numbers, a timestamp as a date.
#include <algorithm>
#include <bit>
#include <cmath>

#include "msgtree.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 200;

struct Head {
    enum Kind : u8 { kUnsigned, kSigned, kNil, kBool, kFloat, kDouble, kText, kBin, kExt, kArray, kMap } kind = kNil;
    u64 n = 0;       // the number's bits, or how many bytes, items or pairs
    int ext = 0;     // an extension's type
    const char* name = "";
};

// 1 read (*at moved past it), 0 the bytes end in it, -1 there is none such (0xc1).
int head_of(std::string_view b, u64* at, Head* h) {
    if (*at >= b.size()) return 0;
    const u8 c = static_cast<u8>(b[*at]);
    if (c < 0x80) return *h = {Head::kUnsigned, c, 0, "fixint"}, ++*at, 1;
    if (c >= 0xE0) return *h = {Head::kSigned, static_cast<u64>(static_cast<i64>(static_cast<signed char>(c))), 0, "fixint"}, ++*at, 1;
    if (c < 0x90) return *h = {Head::kMap, c & 15u, 0, ""}, ++*at, 1;
    if (c < 0xA0) return *h = {Head::kArray, c & 15u, 0, ""}, ++*at, 1;
    if (c < 0xC0) return *h = {Head::kText, c & 31u, 0, "text"}, ++*at, 1;
    // (From 0xc0 on: what it is, the bytes of the number after it, and a fixext's length.)
    struct Row {
        Head::Kind kind;
        u8 bytes, fixed;
        const char* name;
    };
    static constexpr Row kRows[32] = {
        {Head::kNil, 0, 0, ""}, {Head::kNil, 9, 0, ""}, {Head::kBool, 0, 0, ""}, {Head::kBool, 0, 0, ""},
        {Head::kBin, 1, 0, "bytes"}, {Head::kBin, 2, 0, "bytes"}, {Head::kBin, 4, 0, "bytes"},
        {Head::kExt, 1, 0, ""}, {Head::kExt, 2, 0, ""}, {Head::kExt, 4, 0, ""},
        {Head::kFloat, 4, 0, "float"}, {Head::kDouble, 8, 0, "double"},
        {Head::kUnsigned, 1, 0, "uint8"}, {Head::kUnsigned, 2, 0, "uint16"}, {Head::kUnsigned, 4, 0, "uint32"}, {Head::kUnsigned, 8, 0, "uint64"},
        {Head::kSigned, 1, 0, "int8"}, {Head::kSigned, 2, 0, "int16"}, {Head::kSigned, 4, 0, "int32"}, {Head::kSigned, 8, 0, "int64"},
        {Head::kExt, 0, 1, ""}, {Head::kExt, 0, 2, ""}, {Head::kExt, 0, 4, ""}, {Head::kExt, 0, 8, ""}, {Head::kExt, 0, 16, ""},
        {Head::kText, 1, 0, "text"}, {Head::kText, 2, 0, "text"}, {Head::kText, 4, 0, "text"},
        {Head::kArray, 2, 0, ""}, {Head::kArray, 4, 0, ""}, {Head::kMap, 2, 0, ""}, {Head::kMap, 4, 0, ""},
    };
    const Row& r = kRows[c - 0xC0];
    if (r.bytes == 9) return -1;
    const u64 whole = 1u + r.bytes + (r.kind == Head::kExt ? 1u : 0u);
    if (b.size() - *at < whole) return 0;
    u64 v = 0;
    for (u32 i = 0; i < r.bytes; ++i) v = v << 8 | static_cast<u8>(b[*at + 1 + i]);
    if (r.kind == Head::kSigned && r.bytes < 8) v = static_cast<u64>(static_cast<i64>(v << (64 - 8 * r.bytes)) >> (64 - 8 * r.bytes));
    if (r.kind == Head::kBool) v = c & 1;
    *h = {r.kind, r.fixed ? r.fixed : v, 0, r.name};
    if (r.kind == Head::kExt) h->ext = static_cast<signed char>(b[*at + whole - 1]);
    *at += whole;
    return 1;
}

u64 big(std::string_view b) {
    u64 v = 0;
    for (const char c : b) v = v << 8 | static_cast<u8>(c);
    return v;
}

struct Pack {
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

    bool value(u32 node, u64* at, u64 end, int deep) {
        const u64 from = t[node].at, start = *at;
        const std::string_view in = b.substr(0, end);
        if (deep > kDeepest) return fail(node, start, "nested deeper than " + std::to_string(kDeepest));
        Head h;
        if (const int r = head_of(in, at, &h); r <= 0) {
            t[node].len = std::max<u64>((r ? start + 1 : end) - from, 1);
            return fail(node, start, r ? "no value: c1 is never used" : start >= end ? "cut short: a value is missing" : "cut short: the bytes end in a value's head");
        }
        t[node].head = static_cast<u32>(*at - from);
        t[node].len = *at - from;
        MsgNode& x = t[node];
        x.type = h.name;
        switch (h.kind) {
            case Head::kUnsigned: x.value = std::to_string(h.n); break;
            case Head::kSigned: x.value = std::to_string(static_cast<i64>(h.n)); break;
            case Head::kNil: x.value = "null"; break;
            case Head::kBool: x.value = h.n ? "true" : "false"; break;
            case Head::kFloat: x.value = msg_float(static_cast<double>(std::bit_cast<float>(static_cast<u32>(h.n))), true); break;
            case Head::kDouble: x.value = msg_float(std::bit_cast<double>(h.n)); break;
            case Head::kArray:
            case Head::kMap: return group(node, at, end, h, deep);
            case Head::kText:
            case Head::kBin:
            case Head::kExt: return bytes(node, at, end, h, deep);
        }
        reached(*at);
        return true;
    }

    bool bytes(u32 node, u64* at, u64 end, const Head& h, int deep) {
        const u64 there = std::min(h.n, end - *at), inside = *at;
        const std::string_view in = b.substr(*at, there);
        *at += there;
        MsgNode& x = t[node];
        x.len = *at - x.at;
        const bool cut = there < h.n;
        reached(*at);
        auto done = [&] { return !cut || fail(node, t[node].at, msg_cut(there, h.n)); };
        if (h.kind == Head::kText) {
            x.value = msg_text(in), x.quoted = true;
            return done();
        }
        const std::string size = std::to_string(in.size());
        if (h.kind == Head::kExt) {
            x.type = "extension " + std::to_string(h.ext) + ", " + size;
            if (h.ext == -1 && !cut && (in.size() == 4 || in.size() == 8 || in.size() == 12)) {
                const u64 v = in.size() == 12 ? big(in.substr(4)) : big(in);
                const i64 seconds = static_cast<i64>(in.size() == 8 ? v & 0x3FFFFFFFF : v);
                x.value = msg_time(seconds, in.size() == 4 ? 0 : static_cast<u32>(in.size() == 8 ? v >> 34 : big(in.substr(0, 4))));
                x.type = "timestamp " + std::to_string(in.size() * 8);
                if (!x.value.empty()) return true;
                x.value = std::to_string(seconds);
                return true;
            }
        }
        x.reads = kReadMsgpack;
        const auto it = ask.chosen.find(x.at);
        x.reading = it != ask.chosen.end() && it->second < 3 ? it->second : 0;
        if (x.reading == 2) {
            x.kind = MsgNode::kList;
            x.type = (h.kind == Head::kExt ? x.type : "bytes, " + size) + ", MessagePack inside";
            u64 to = inside;
            for (u32 i = 0; to < *at && !t.full && !stop.stop_requested(); ++i) {
                const u32 n = t.add(node, "[" + std::to_string(i) + "]", to);
                if (!value(n, &to, *at, deep + 1)) {
                    if (cut) return false;
                    t.bad(fault_node, fault_at, fault);
                    break;
                }
            }
            return done();
        }
        x.value = x.reading == 1 ? msg_text(in) : msg_bytes(in);
        x.quoted = x.reading == 1;
        x.word = !x.quoted;
        if (h.kind == Head::kBin) x.type = (x.quoted ? "text in bytes, " : "bytes, ") + size;
        return done();
    }

    bool group(u32 node, u64* at, u64 end, const Head& h, int deep) {
        const bool map = h.kind == Head::kMap;
        t[node].kind = map ? MsgNode::kMap : MsgNode::kList;
        for (u64 i = 0; i < h.n; ++i) {
            if (t.full || stop.stop_requested()) return true;
            const u64 from = *at;
            if (from >= end) {
                t[node].len = end - t[node].at;
                return fail(node, from, "cut short: " + std::to_string(i) + " of its " + std::to_string(h.n) + (map ? " pairs" : " items") + " are there");
            }
            const u32 n = t.add(node, map ? std::string() : "[" + std::to_string(i) + "]", from);
            const bool good = map ? pair(n, at, end, deep) : value(n, at, end, deep + 1);
            t[node].len = std::max(*at, t[n].at + t[n].len) - t[node].at;
            if (!good) return false;
        }
        reached(*at);
        return true;
    }

    // A map's pair: the value, named by its key where that is a text or a
    // number; else the two of them.
    bool pair(u32 n, u64* at, u64 end, int deep) {
        const u64 from = *at;
        u64 key = from;
        Head h;
        const int r = head_of(b.substr(0, end), &key, &h);
        const bool bytes = h.kind == Head::kText || h.kind == Head::kBin;
        if (r > 0 && (h.kind == Head::kUnsigned || h.kind == Head::kSigned || (bytes && h.n <= end - key))) {
            const std::string_view in = bytes ? b.substr(key, h.n) : std::string_view();
            if (!bytes) t[n].name = h.kind == Head::kSigned ? std::to_string(static_cast<i64>(h.n)) : std::to_string(h.n);
            else if (h.kind == Head::kBin) t[n].name = "h'" + msg_bytes(in.substr(0, 32)) + "'";
            else if (!in.empty() && in.size() <= 200 && msg_printable(in) && in.find_first_of("\n\r\t") == std::string_view::npos) t[n].name = in;
            else t[n].name = msg_text(in.substr(0, 200));
            *at = bytes ? key + h.n : key;
            reached(*at);
            return value(n, at, end, deep + 1);
        }
        t[n].name = "pair";
        t[n].kind = MsgNode::kMap;
        for (const char* part : {"key", "value"}) {
            const u32 k = t.add(n, part, *at);
            const bool good = value(k, at, end, deep + 2);
            t[n].len = std::max(*at, t[k].at + t[k].len) - from;
            if (!good) return false;
        }
        return true;
    }
};

int skip(std::string_view b, u64* at, int deep) {
    if (deep > kDeepest) return -1;
    Head h;
    if (const int r = head_of(b, at, &h); r <= 0) return r;
    if (h.kind == Head::kText || h.kind == Head::kBin || h.kind == Head::kExt) return h.n > b.size() - *at ? 0 : (*at += h.n, 1);
    if (h.kind != Head::kArray && h.kind != Head::kMap) return 1;
    for (u64 i = 0; i < (h.kind == Head::kMap ? h.n * 2 : h.n); ++i)
        if (const int r = skip(b, at, deep + 1); r <= 0) return r;
    return 1;
}

}  // namespace

int msg_pack_fits(std::string_view b) {
    u64 at = 0;
    Head h;
    if (head_of(b, &at, &h) != 1 || (h.kind != Head::kMap && h.kind != Head::kArray)) return 0;  // (one number or text says nothing)
    for (at = 0; at < b.size();)
        if (skip(b, &at, 0) != 1) return 0;
    return b.size() > 2 ? 55 : 15;
}

bool msg_pack_read(const MsgAsk& ask, MsgTree* out, std::string*, std::stop_token stop) {
    Pack p{ask, *out, stop, *ask.bytes, 0, 0, {}};
    MsgTree& t = *out;
    u64 at = t.from;
    if (skip(p.b, &at, 0) != 1 || at == t.size) {  // (one value: the whole file)
        const u32 root = t.add(MsgNode::kNone, "value", t.from);
        at = t.from;
        if (!p.value(root, &at, t.size, 0)) t.stop(p.fault_node, p.fault_at, p.fault);
        return true;
    }
    const u32 root = t.add(MsgNode::kNone, "values", t.from);
    t[root].kind = MsgNode::kList;
    at = t.from;
    for (u32 i = 0; at < t.size && !t.full && !stop.stop_requested(); ++i) {
        const u32 n = t.add(root, "[" + std::to_string(i) + "]", at);
        if (!p.value(n, &at, t.size, 0)) {
            t.stop(p.fault_node, p.fault_at, p.fault);
            break;
        }
    }
    t[root].len = t.to - t.from;
    return true;
}

}  // namespace blit

// Protocol Buffers as a tree (msgtree.hpp): by the wire format alone, which
// has each field's number and how long it is but not its type, or by a
// .proto (protofile.hpp), which names them. What has no type is read as
// what it looks like (text, a message inside, else bytes), and can be read
// another way (`t` in the tree).
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "msgtree.hpp"
#include "protofile.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 100;  // (protobuf's own limit)

enum Wire : u8 { kVarint = 0, kFixed64 = 1, kLength = 2, kGroup = 3, kGroupEnd = 4, kFixed32 = 5 };

// A varint at *at (moved past it): 1 read, 0 the bytes end in it, -1 it is longer than one can be.
int varint(std::string_view b, u64* at, u64 end, u64* v) {
    *v = 0;
    for (u32 i = 0; i < 10; ++i) {
        if (*at + i >= end) return 0;
        const u8 c = static_cast<u8>(b[*at + i]);
        *v |= static_cast<u64>(c & 0x7F) << (7 * i);
        if (!(c & 0x80)) return *at += i + 1, 1;
    }
    return -1;
}

u64 little(std::string_view b, u64 at, u32 n) {
    u64 v = 0;
    for (u32 i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>(b[at + i])) << (8 * i);
    return v;
}

i64 zigzag(u64 v) { return static_cast<i64>(v >> 1) ^ -static_cast<i64>(v & 1); }

// Whether bytes are fields one after another: 1 to their end, 0 cut short in the last, -1 no.
// (What is in a length's bytes is not looked at. *most: the highest number met.)
int wire_check(std::string_view b, u64 at, u64 end, u32* most = nullptr) {
    std::vector<u32> groups;
    while (at < end) {
        u64 key = 0, v = 0;
        int r = varint(b, &at, end, &key);
        if (r <= 0) return r;
        const u64 number = key >> 3;
        if (!number || number > 536'870'911) return -1;
        if (most) *most = std::max(*most, static_cast<u32>(number));
        switch (key & 7) {
            case kVarint:
                if ((r = varint(b, &at, end, &v)) <= 0) return r;
                break;
            case kFixed64:
            case kFixed32:
                if (end - at < ((key & 7) == kFixed64 ? 8 : 4)) return 0;
                at += (key & 7) == kFixed64 ? 8 : 4;
                break;
            case kLength:
                if ((r = varint(b, &at, end, &v)) <= 0) return r;
                if (v > end - at) return 0;
                at += v;
                break;
            case kGroup:
                if (groups.size() >= kDeepest) return -1;
                groups.push_back(static_cast<u32>(number));
                break;
            case kGroupEnd:
                if (groups.empty() || groups.back() != number) return -1;
                groups.pop_back();
                break;
            default: return -1;
        }
    }
    return groups.empty() ? 1 : 0;
}

struct Proto {
    const MsgAsk& ask;
    MsgTree& t;
    std::stop_token stop;
    std::string_view b;
    ProtoFile schema;
    struct Fault {
        u32 node;
        u64 at;
        std::string text;
    } fault{};

    bool fail(u32 node, u64 at, std::string text) { return fault = {node, at, std::move(text)}, false; }
    void reached(u64 at) { t.to = std::max(t.to, at); }

    // A value in a node, as its type says (kNamed: an enum). False: these are not its bytes.
    static bool wire_of(ProtoField::Type type, bool named_enum, Wire* w) {
        switch (type) {
            case ProtoField::kDouble:
            case ProtoField::kFixed64:
            case ProtoField::kSfixed64: return *w = kFixed64, true;
            case ProtoField::kFloat:
            case ProtoField::kFixed32:
            case ProtoField::kSfixed32: return *w = kFixed32, true;
            case ProtoField::kString:
            case ProtoField::kBytes: return *w = kLength, true;
            case ProtoField::kNamed: return *w = named_enum ? kVarint : kLength, true;
            default: return *w = kVarint, true;
        }
    }
    const ProtoEnum* enum_of(const ProtoField& f) const {
        const auto it = f.of.empty() ? schema.enums.end() : schema.enums.find(f.of);
        return it == schema.enums.end() ? nullptr : &it->second;
    }

    void number(MsgNode& n, const ProtoField& f, u64 v) {
        n.type = proto_type_name(f.type);
        switch (f.type) {
            case ProtoField::kDouble: n.value = msg_float(std::bit_cast<double>(v)); break;
            case ProtoField::kFloat: n.value = msg_float(static_cast<double>(std::bit_cast<float>(static_cast<u32>(v))), true); break;
            case ProtoField::kInt32:
            case ProtoField::kSfixed32: n.value = std::to_string(static_cast<i32>(v)); break;
            case ProtoField::kInt64:
            case ProtoField::kSfixed64: n.value = std::to_string(static_cast<i64>(v)); break;
            case ProtoField::kUint32:
            case ProtoField::kFixed32: n.value = std::to_string(static_cast<u32>(v)); break;
            case ProtoField::kSint32: n.value = std::to_string(static_cast<i32>(zigzag(v & 0xFFFFFFFF))); break;
            case ProtoField::kSint64: n.value = std::to_string(zigzag(v)); break;
            case ProtoField::kBool: n.value = v ? "true" : "false"; break;
            case ProtoField::kNamed: {
                const ProtoEnum* e = enum_of(f);
                const i64 k = static_cast<i32>(v);
                const auto it = e ? e->values.find(k) : decltype(e->values.find(k)){};
                const bool named = e && it != e->values.end();
                n.value = named ? it->second : std::to_string(k);
                n.word = named;
                n.type = e ? e->name + (named ? ", " + std::to_string(k) : ", which has no " + std::to_string(k)) : "enum";
                break;
            }
            default: n.value = std::to_string(v); break;
        }
    }

    // One with no type: by the reading chosen for it, else as it looks.
    u8 chosen(u64 at, u8 reads, u8 otherwise) const {
        const auto it = ask.chosen.find(at);
        return it != ask.chosen.end() && it->second < msg_readings(reads).size() ? it->second : otherwise;
    }
    void untyped(MsgNode& n, Wire w, u64 v, u64 key) {
        if (w == kVarint) {
            n.reads = kReadVarint, n.reading = chosen(key, kReadVarint, 0);
            n.value = n.reading == 1 ? std::to_string(zigzag(v)) : n.reading == 2 && v < 2 ? (v ? "true" : "false") : v >> 63 ? std::to_string(static_cast<i64>(v)) : std::to_string(v);
            n.type = n.reading == 1 ? "varint, zigzag" : "varint";
            return;
        }
        // (A number that a floating-point one would write is one; the rest are whole.)
        const bool wide = w == kFixed64;
        const double d = wide ? std::bit_cast<double>(v) : static_cast<double>(std::bit_cast<float>(static_cast<u32>(v)));
        const bool like = v == 0 ? wide : std::isfinite(d) && std::abs(d) >= 1e-9 && std::abs(d) < 1e15;
        n.reads = wide ? kReadFixed64 : kReadFixed32;
        n.reading = chosen(key, n.reads, like ? 0 : 1);
        n.value = n.reading == 0 ? msg_float(d, !wide) : n.reading == 1 ? std::to_string(v) : std::to_string(wide ? static_cast<i64>(v) : static_cast<i64>(static_cast<i32>(v)));
        n.type = std::string(wide ? "64-bit" : "32-bit") + (n.reading == 0 ? (wide ? ", as a double" : ", as a float") : n.reading == 2 ? ", signed" : "");
    }

    // Numbers packed one after another in a length's bytes.
    bool packed(u32 node, u64 at, u64 end, Wire w, const ProtoField* f) {
        t[node].kind = MsgNode::kList;
        for (u32 i = 0; at < end; ++i) {
            if (t.full || stop.stop_requested()) return true;
            const u64 from = at;
            const u32 n = t.add(node, "[" + std::to_string(i) + "]", at);
            u64 v = 0;
            const int r = w == kVarint ? varint(b, &at, end, &v) : end - at < (w == kFixed64 ? 8u : 4u) ? 0 : 1;
            if (r <= 0) {
                t[n].len = r ? 1 : end - from;
                return fail(n, from, r ? "a varint longer than ten bytes" : "cut short");
            }
            if (w != kVarint) v = little(b, at, w == kFixed64 ? 8 : 4), at += w == kFixed64 ? 8 : 4;
            t[n].len = at - from;
            if (f) number(t[n], *f, v);
            else untyped(t[n], w, v, from), t[n].reads = 0;
            reached(at);
        }
        return true;
    }

    // The bytes a length says, in a node (its head set): text, bytes, a
    // message, or numbers. `cut`: the file ends before they do.
    bool length(u32 node, u64 at, u64 end, const ProtoField* f, bool cut, int deep) {
        const std::string_view in = b.substr(at, end - at);
        const std::string size = std::to_string(in.size());
        auto text = [&](const std::string& type) {
            t[node].value = msg_text(in);
            t[node].quoted = true;
            t[node].type = type;
            reached(end);
        };
        auto bytes = [&](const std::string& type) {
            t[node].value = msg_bytes(in);
            t[node].word = true;
            t[node].type = type + ", " + size;
            reached(end);
        };
        if (f) {
            if (f->type == ProtoField::kString) return text("string"), true;
            if (f->type == ProtoField::kBytes) return bytes("bytes"), true;
            if (f->type != ProtoField::kNamed || enum_of(*f)) {
                Wire w{};
                wire_of(f->type, true, &w);
                t[node].type = std::string(f->type == ProtoField::kNamed ? f->of : proto_type_name(f->type)) + ", packed";
                return packed(node, at, end, w, f);
            }
            if (const ProtoMessage* m = schema.message(f->of)) return message(node, at, end, m, deep + 1);
        }
        t[node].reads = kReadLength;
        const u64 key = t[node].at;
        const int wire = in.empty() ? -1 : wire_check(b, at, end);
        const bool fields = (wire == 1 || (wire == 0 && cut)) && deep < kDeepest;
        const bool readable = msg_printable(in);
        // (Text that reads as fields too: one of a message's keys is a line's end, text seldom starts with one.)
        const u8 like = in.empty() ? 1 : fields && (!readable || in[0] == '\n' || in[0] == '\r' || in[0] == '\t') ? 0 : readable ? 1 : 2;
        const u8 reading = chosen(key, kReadLength, like);
        t[node].reading = reading;
        switch (reading) {
            case 0: return message(node, at, end, nullptr, deep + 1);
            case 1: return text(in.empty() ? "empty" : "text"), true;
            case 2: return bytes("bytes"), true;
            default:
                t[node].type = "packed";
                return packed(node, at, end, reading == 3 ? kVarint : reading == 4 ? kFixed32 : kFixed64, nullptr);
        }
    }

    // What a message of a well-known type stands for.
    void known(u32 node, const ProtoMessage& m) {
        if (!m.name.starts_with("google.protobuf.")) return;
        const std::string_view name = std::string_view(m.name).substr(16);
        i64 seconds = 0, nanos = 0;
        const MsgNode* value = nullptr;
        for (u32 c = t[node].first; c != MsgNode::kNone; c = t[c].next) {
            if (t[c].name == "seconds") seconds = std::strtoll(t[c].value.c_str(), nullptr, 10);
            if (t[c].name == "nanos") nanos = std::strtoll(t[c].value.c_str(), nullptr, 10);
            if (t[c].name == "value") value = &t[c];
        }
        if (name == "Timestamp") {
            t[node].value = msg_time(seconds, nanos > 0 ? static_cast<u32>(nanos) : 0);
        } else if (name == "Duration") {
            const std::string part = msg_time(0, static_cast<u32>(std::min<i64>(std::abs(nanos), 999'999'999)));  // (its ".5Z")
            t[node].value = (seconds < 0 || nanos < 0 ? "-" : "") + std::to_string(std::abs(seconds)) + part.substr(19, part.size() - 20) + "s";
        } else if (name.ends_with("Value") && name != "Value" && name != "ListValue" && value && value->kind == MsgNode::kValue) {
            t[node].quoted = value->quoted;
            std::string v = value->value;
            t[node].value = std::move(v);
        }
    }

    bool message(u32 node, u64 at, u64 end, const ProtoMessage* m, int deep) {
        t[node].kind = MsgNode::kMap;
        if (m) t[node].type = m->name, t[node].ref = 1;
        if (deep > kDeepest) return fail(node, at, "messages nested deeper than " + std::to_string(kDeepest));
        const bool good = fields(node, &at, end, m, 0, deep);
        if (m) known(node, *m);
        return good;
    }

    // Fields up to `end` (or the end of the group whose number is given), `*at` moved past them.
    bool fields(u32 node, u64* at, u64 end, const ProtoMessage* m, u32 group, int deep) {
        while (*at < end) {
            if (t.full || stop.stop_requested()) return true;
            const u64 from = *at;
            u64 key = 0, v = 0;
            int r = varint(b, at, end, &key);
            const u64 num = key >> 3;
            const u32 wire = static_cast<u32>(key & 7);
            auto no_field = [&](std::string why) {
                const u32 n = t.add(node, "?", from);
                t[n].len = std::max<u64>(*at - from, 1);
                return fail(n, from, std::move(why));
            };
            if (r < 0) return no_field("no field's key: a varint longer than ten bytes");
            if (r == 0) return *at = end, no_field("the bytes end in a field's key");
            if (!num || num > 536'870'911) return no_field("no field's key: " + std::to_string(num) + " is no field's number");
            if (wire > 5) return no_field("no field's key: there is no wire type " + std::to_string(wire));
            if (wire == kGroupEnd) {
                if (num == group) return reached(*at), true;
                return no_field("the end of a group " + std::to_string(num) + " that was not begun");
            }
            const ProtoField* f = m ? m->find(static_cast<u32>(num)) : nullptr;
            const u32 n = t.add(node, f ? f->name : std::to_string(num), from);
            if (t.full) return true;
            if (f) t[n].def = f->line, t[n].def_file = f->file;
            const u64 after_key = *at;
            // Its type, where the bytes are what that type writes.
            const ProtoField* typed = f;
            Wire want{};
            if (f) {
                wire_of(f->type, enum_of(*f) != nullptr, &want);
                const bool numbers = want != kLength;
                if (f->map ? wire != kLength : wire != want && !(numbers && wire == kLength) && !(wire == kGroup && want == kLength && f->type == ProtoField::kNamed)) typed = nullptr;
            }
            const std::string beside = !m || typed ? "" : f ? std::string(", not the ") + (f->of.empty() ? proto_type_name(f->type) : f->of) + " that the .proto says" : ", not in the .proto";
            bool good = true;
            switch (wire) {
                case kVarint:
                    if ((r = varint(b, at, end, &v)) <= 0) {
                        t[n].len = (r ? *at : end) - from;
                        return fail(n, from, r ? "a varint longer than ten bytes" : "cut short: the bytes end in its number");
                    }
                    if (typed) number(t[n], *typed, v);
                    else untyped(t[n], kVarint, v, from);
                    break;
                case kFixed64:
                case kFixed32: {
                    const u32 size = wire == kFixed64 ? 8 : 4;
                    if (end - *at < size) return t[n].len = end - from, fail(n, from, msg_cut(end - *at, size));
                    v = little(b, *at, size);
                    *at += size;
                    if (typed) number(t[n], *typed, v);
                    else untyped(t[n], static_cast<Wire>(wire), v, from);
                    break;
                }
                case kLength: {
                    if ((r = varint(b, at, end, &v)) <= 0) {
                        t[n].len = (r ? *at : end) - from;
                        return fail(n, from, r ? "its length is a varint longer than ten bytes" : "cut short: the bytes end in its length");
                    }
                    const u64 there = std::min(v, end - *at), to = *at + there;
                    t[n].head = static_cast<u32>(*at - from);
                    t[n].len = to - from;
                    const bool cut = there < v;
                    if (typed && typed->map) good = entry(n, *at, to, *typed, deep);
                    else if (typed && m->name == "google.protobuf.Any" && num == 2) good = any(node, n, *at, to, typed, cut, deep);
                    else good = length(n, *at, to, typed, cut, deep);
                    *at = to;
                    if (cut) {
                        // (Cut short inside, if it was read that far.)
                        if (good) fail(n, from, msg_cut(there, v));
                        t[n].type += beside;
                        return false;
                    }
                    break;
                }
                case kGroup: {
                    t[n].kind = MsgNode::kMap;
                    t[n].type = "group";
                    t[n].head = static_cast<u32>(*at - from);
                    if (deep >= kDeepest) return fail(n, from, "groups nested deeper than " + std::to_string(kDeepest));
                    const u64 inside = *at;
                    good = fields(n, at, end, typed ? schema.message(typed->of) : nullptr, static_cast<u32>(num), deep + 1);
                    t[n].len = *at - from;
                    if (!good) return false;  // (nothing says where it ends)
                    if (*at >= end && !group_ended(inside, *at, static_cast<u32>(num))) return fail(n, from, "a group that does not end");
                    break;
                }
                default: break;
            }
            t[n].type += beside;
            t[n].len = *at - from;
            if (!t[n].head && wire != kGroup) t[n].head = static_cast<u32>(after_key - from);
            if (!good) t.bad(fault.node, fault.at, fault.text);  // (its length says where the next one is)
            else if (!t.full) reached(*at);
        }
        return true;
    }
    // Whether the bytes up to `at` end with the end of a group.
    bool group_ended(u64 from, u64 at, u32 num) const {
        for (u32 n = 1; n <= 5 && at >= from + n; ++n) {
            u64 k = at - n, v = 0;
            if (varint(b, &k, at, &v) == 1 && k == at && v == (static_cast<u64>(num) << 3 | kGroupEnd)) return true;
        }
        return false;
    }

    // A map's entry: a message of its key and its value.
    bool entry(u32 node, u64 at, u64 end, const ProtoField& f, int deep) {
        ProtoMessage m;
        ProtoField key = f, value = f;
        key.map = value.map = false;
        key.name = "key", key.type = f.key, key.of.clear(), key.number = 1;
        value.name = "value", value.number = 2;
        m.fields = {std::move(key), std::move(value)};
        const bool good = message(node, at, end, &m, deep + 1);
        t[node].type = "map entry";
        const MsgNode *k = nullptr, *v = nullptr;
        for (u32 c = t[node].first; c != MsgNode::kNone; c = t[c].next) (t[c].name == "key" ? k : v) = &t[c];
        if (k && v && (v->kind == MsgNode::kValue || !v->value.empty())) t[node].value = k->value + " \xE2\x86\x92 " + v->value;
        return good;
    }

    // An Any's value: the message its type_url names, where the .proto has it.
    bool any(u32 node, u32 n, u64 at, u64 end, const ProtoField* f, bool cut, int deep) {
        for (u32 c = t[node].first; c != MsgNode::kNone; c = t[c].next) {
            if (t[c].name != "type_url") continue;
            std::string_view url = t[c].value;
            if (url.ends_with('"')) url.remove_suffix(1);
            if (const ProtoMessage* m = schema.message(url.substr(url.rfind('/') + 1))) return message(n, at, end, m, deep + 1);
        }
        return length(n, at, end, f, cut, deep);
    }

    bool begin(std::string* why, const ProtoMessage** m) {
        *m = nullptr;
        if (ask.description.empty()) return true;
        if (!proto_file(ask.description, ask.roots, ask.file, &schema, why)) return false;
        t.files = schema.files;
        *m = schema.message(ask.message.empty() ? schema.own.front() : ask.message);
        if (!*m) return *why = "There is no message " + ask.message + " in the .proto any more", false;
        return true;
    }
};

}  // namespace

int msg_proto_fits(std::string_view b) {
    u32 most = 0;
    if (b.empty() || msg_printable(b) || wire_check(b, 0, b.size(), &most) != 1) return 0;
    return most <= 1000 ? 40 : 10;
}

int msg_proto_stream_fits(std::string_view b) {
    u64 at = 0;
    u32 most = 0, n = 0;
    while (at < b.size()) {
        u64 len = 0;
        if (varint(b, &at, b.size(), &len) != 1 || len > b.size() - at || wire_check(b, at, at + len, &most) != 1) return 0;
        at += len;
        ++n;
    }
    return n && !msg_printable(b) && most <= 1000 && b.size() > n ? 45 : 0;  // (b.size() > n: not all of them empty)
}

bool msg_proto_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop) {
    Proto p{ask, *out, stop, *ask.bytes, {}, {}};
    const ProtoMessage* m = nullptr;
    if (!p.begin(why, &m)) return false;
    const u32 root = out->add(MsgNode::kNone, m ? m->name : "message", out->from);
    if (m) (*out)[root].def = m->line, (*out)[root].def_file = m->file;
    if (!p.message(root, out->from, out->size, m, 0)) out->stop(p.fault.node, p.fault.at, p.fault.text);
    (*out)[root].type.clear();
    (*out)[root].len = out->to - out->from;
    return true;
}

bool msg_proto_stream_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop) {
    Proto p{ask, *out, stop, *ask.bytes, {}, {}};
    const ProtoMessage* m = nullptr;
    if (!p.begin(why, &m)) return false;
    MsgTree& t = *out;
    const u32 root = t.add(MsgNode::kNone, m ? m->name : "messages", t.from);
    t[root].kind = MsgNode::kList;
    u64 at = t.from;
    for (u32 i = 0; at < t.size && !t.full && !stop.stop_requested(); ++i) {
        const u64 from = at;
        const u32 n = t.add(root, "[" + std::to_string(i) + "]", at);
        u64 len = 0;
        if (const int r = varint(p.b, &at, t.size, &len); r <= 0) {
            t[n].len = t.size - from;
            t.stop(n, from, r ? "no message's length: a varint longer than ten bytes" : "the bytes end in a message's length");
            break;
        }
        const u64 there = std::min(len, t.size - at);
        t[n].head = static_cast<u32>(at - from);
        t[n].len = at + there - from;
        const bool good = p.message(n, at, at + there, m, 0);
        t[n].type.clear();
        if (there < len) {
            if (good) p.fail(n, from, msg_cut(there, len));
            t.stop(p.fault.node, p.fault.at, p.fault.text);
            break;
        }
        if (!good) t.bad(p.fault.node, p.fault.at, p.fault.text);
        at += there;
        if (!t.full) p.reached(at);
    }
    t[root].len = t.to - t.from;
    return true;
}

}  // namespace blit

// A Perfetto trace into a TraceIndex (tracereaders.hpp): the protobuf wire
// format read directly (no libprotobuf), for the few messages a timeline
// needs (docs/research/blit/native-gpu.md 5; field numbers as Perfetto's
// .proto files give them):
// - Trace: packets (1), each a TracePacket;
// - TracePacket: timestamp (8), timestamp_clock_id (58), its sequence (10),
//   sequence_flags (13), incremental_state_cleared (41), track_event (11),
//   interned_data (12), trace_packet_defaults (59), track_descriptor (60),
//   clock_snapshot (6), compressed_packets (50, deflate);
// - TrackEvent: type (9: begin, end, instant, counter), track_uuid (11),
//   name_iid (10) or name (23), category_iids (3) or categories (22),
//   counter_value (30) or double_counter_value (44), flow_ids (47, 36),
//   terminating_flow_ids (48), debug_annotations (4), source_location (33)
//   or source_location_iid (34);
// - TrackDescriptor: uuid (1), parent_uuid (5), name (2) or static_name
//   (10), process (3), thread (4), counter (8);
// - InternedData: event_categories (1), event_names (2),
//   debug_annotation_names (3), each an iid (1) and a name (2);
//   source_locations (4), each an iid (1), file_name (2), line_number (4).
// Interning is per sequence, cleared with its incremental state; a
// sequence's incremental clocks (an SDK's deltas) are made absolute from
// its clock snapshot. Checked on rocprofv3 1.4.1's (Perfetto v44) of an
// MI300X run, and on what the SDK writes.
#include <zlib.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <ranges>
#include <set>
#include <unordered_map>

#include "tracereaders.hpp"

namespace blit {

namespace {

// One field of a message as read: its number, its wire type, and its value
// (a varint's or a fixed's as a number; a length-delimited one's bytes).
struct Field {
    u32 num = 0;
    u8 wire = 0;
    u64 v = 0;
    std::string_view bytes;
};

class Reader {
public:
    explicit Reader(std::string_view b) : b_(b) {}
    bool next(Field* f) {
        if (at_ >= b_.size() || bad_) return false;
        u64 key = 0;
        if (!varint(&key)) return bad_ = true, false;
        f->num = static_cast<u32>(key >> 3);
        f->wire = static_cast<u8>(key & 7);
        f->bytes = {};
        switch (f->wire) {
            case 0:
                if (!varint(&f->v)) return bad_ = true, false;
                return true;
            case 1:
                if (b_.size() - at_ < 8) return bad_ = true, false;
                f->v = 0;
                for (int i = 7; i >= 0; --i) f->v = (f->v << 8) | static_cast<u8>(b_[at_ + static_cast<size_t>(i)]);
                at_ += 8;
                return true;
            case 5:
                if (b_.size() - at_ < 4) return bad_ = true, false;
                f->v = 0;
                for (int i = 3; i >= 0; --i) f->v = (f->v << 8) | static_cast<u8>(b_[at_ + static_cast<size_t>(i)]);
                at_ += 4;
                return true;
            case 2: {
                u64 n = 0;
                if (!varint(&n) || n > b_.size() - at_) return bad_ = true, false;
                f->bytes = b_.substr(at_, n);
                at_ += n;
                return true;
            }
            default: return bad_ = true, false;
        }
    }
    bool bad() const { return bad_; }

private:
    bool varint(u64* out) {
        u64 r = 0;
        for (int shift = 0; shift < 64 && at_ < b_.size(); shift += 7) {
            const u8 c = static_cast<u8>(b_[at_++]);
            r |= static_cast<u64>(c & 0x7f) << shift;
            if (c < 0x80) return *out = r, true;
        }
        return false;
    }
    std::string_view b_;
    size_t at_ = 0;
    bool bad_ = false;
};

double as_double(u64 bits) {
    double d;
    std::memcpy(&d, &bits, sizeof d);
    return d;
}

// A packed or unpacked repeated varint/fixed64 field's values.
void each_number(const Field& f, auto&& fn) {
    if (f.wire != 2) return fn(f.v);
    // (packed: varints one after another)
    for (size_t at = 0; at < f.bytes.size();) {
        u64 v = 0;
        int shift = 0;
        while (at < f.bytes.size()) {
            const u8 c = static_cast<u8>(f.bytes[at++]);
            v |= static_cast<u64>(c & 0x7f) << shift;
            shift += 7;
            if (c < 0x80) break;
        }
        fn(v);
    }
}

bool inflate_all(std::string_view in, std::string* out) {
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return false;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = static_cast<uInt>(in.size());
    char buf[65536];
    int rc = Z_OK;
    while (rc == Z_OK) {
        z.next_out = reinterpret_cast<Bytef*>(buf);
        z.avail_out = sizeof buf;
        rc = inflate(&z, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) break;
        out->append(buf, sizeof buf - z.avail_out);
        if (out->size() > (2ull << 30)) break;
    }
    inflateEnd(&z);
    return rc == Z_STREAM_END;
}

struct Desc {
    u64 parent = 0;
    std::string name;
    bool process = false, thread = false, counter = false;
    u64 pid = 0, tid = 0;
};

struct Seq {  // a sequence's incremental state
    std::unordered_map<u64, std::string> names, cats, ann, places;
    u64 default_track = 0;
    u32 default_clock = 0;
    struct Clock {
        bool incremental = false;
        u64 mult = 1, last = 0;   // (its own units)
        u64 snap = 0, ref = 0;    // its value at the snapshot, and the trace's clock's then
        bool snapped = false;
    };
    std::unordered_map<u32, Clock> clocks;
};

struct Ev {
    u64 track = 0, t = 0;
    u8 type = 0;  // 1 begin, 2 end, 3 instant, 4 counter
    std::string name, cat, args, place;
    u64 flow = 0;
    double value = 0;
};

class Perfetto {
public:
    std::map<u64, Desc> descs;
    std::vector<Ev> events;
    std::unordered_map<u32, Seq> seqs;
    std::string why;
    u64 packets = 0;
    bool zstd = false;

    bool trace(std::string_view bytes, int depth = 0) {
        Reader r(bytes);
        Field f;
        while (r.next(&f))
            if (f.num == 1 && f.wire == 2) packet(f.bytes, depth);
        return !r.bad();
    }

private:
    void packet(std::string_view b, int depth) {
        ++packets;
        u64 ts = 0;
        bool has_ts = false;
        u32 clock = 0, seq_id = 0, flags = 0;
        bool cleared = false;
        std::string_view event, interned, defaults, desc, snapshot, compressed;
        Reader r(b);
        Field f;
        while (r.next(&f)) {
            switch (f.num) {
                case 8: ts = f.v, has_ts = true; break;
                case 58: clock = static_cast<u32>(f.v); break;
                case 10: seq_id = static_cast<u32>(f.v); break;
                case 13: flags = static_cast<u32>(f.v); break;
                case 41: cleared = f.v != 0; break;
                case 11: event = f.bytes; break;
                case 12: interned = f.bytes; break;
                case 59: defaults = f.bytes; break;
                case 60: desc = f.bytes; break;
                case 6: snapshot = f.bytes; break;
                case 50: compressed = f.bytes; break;
                case 133: zstd = true; break;
                default: break;
            }
        }
        if (!compressed.empty() && depth < 2) {
            std::string inner;
            if (inflate_all(compressed, &inner)) trace(inner, depth + 1);
            return;
        }
        Seq& s = seqs[seq_id];
        if (cleared || (flags & 1)) {  // (SEQ_INCREMENTAL_STATE_CLEARED)
            s.names.clear(), s.cats.clear(), s.ann.clear(), s.places.clear();
            s.default_track = 0, s.default_clock = 0;
            for (auto& [id, c] : s.clocks) c.last = 0;
        }
        if (!snapshot.empty()) read_snapshot(s, snapshot);
        if (!defaults.empty()) read_defaults(s, defaults);
        if (!interned.empty()) read_interned(s, interned);
        if (!desc.empty()) read_desc(desc);
        if (event.empty()) return;
        if (!clock) clock = s.default_clock;
        u64 t = ts;
        if (has_ts && clock) {  // an incremental clock's delta, or another clock's time in its units
            auto it = s.clocks.find(clock);
            if (it != s.clocks.end()) {
                Seq::Clock& c = it->second;
                const u64 own = c.incremental ? (c.last += ts) : ts;
                t = c.snapped ? c.ref + (own - c.snap) * c.mult : own * c.mult;
            }
        }
        read_event(s, event, t);
    }

    void read_snapshot(Seq& s, std::string_view b) {
        // ClockSnapshot: clocks (1) {clock_id 1, timestamp 2, is_incremental 3, unit_multiplier_ns 4}; primary_trace_clock (2).
        struct C {
            u32 id = 0;
            u64 ts = 0, mult = 1;
            bool inc = false;
        };
        std::vector<C> cs;
        u32 primary = 6;  // (BUILTIN_CLOCK_BOOTTIME)
        Reader r(b);
        Field f;
        while (r.next(&f)) {
            if (f.num == 2 && f.wire == 0) primary = static_cast<u32>(f.v);
            if (f.num != 1 || f.wire != 2) continue;
            C c;
            Reader q(f.bytes);
            Field g;
            while (q.next(&g)) {
                if (g.num == 1) c.id = static_cast<u32>(g.v);
                else if (g.num == 2) c.ts = g.v;
                else if (g.num == 3) c.inc = g.v != 0;
                else if (g.num == 4) c.mult = std::max<u64>(1, g.v);
            }
            cs.push_back(c);
        }
        u64 ref = 0;
        bool have_ref = false;
        for (const C& c : cs)
            if (c.id == primary) ref = c.ts, have_ref = true;
        for (const C& c : cs) {
            if (c.id < 64) continue;  // (the builtin clocks: their times are ns as they are)
            Seq::Clock& k = s.clocks[c.id];
            k.incremental = c.inc;
            k.mult = c.mult;
            k.snap = c.ts;
            k.last = c.ts;
            k.ref = ref;
            k.snapped = have_ref;
        }
    }

    void read_defaults(Seq& s, std::string_view b) {
        // TracePacketDefaults: timestamp_clock_id (58), track_event_defaults (11) {track_uuid 11}.
        Reader r(b);
        Field f;
        while (r.next(&f)) {
            if (f.num == 58) s.default_clock = static_cast<u32>(f.v);
            if (f.num == 11 && f.wire == 2) {
                Reader q(f.bytes);
                Field g;
                while (q.next(&g))
                    if (g.num == 11) s.default_track = g.v;
            }
        }
    }

    // A SourceLocation as "file:line" ("": it names no file).
    static std::string source_of(std::string_view b, u64* iid) {
        std::string file;
        u64 line = 1;
        Reader r(b);
        Field f;
        while (r.next(&f)) {
            if (f.num == 1 && f.wire == 0) *iid = f.v;
            else if (f.num == 2 && f.wire == 2) file = std::string(f.bytes);
            else if (f.num == 4 && f.wire == 0) line = f.v;
        }
        return file.empty() ? file : file + ":" + std::to_string(line);
    }

    void read_interned(Seq& s, std::string_view b) {
        Reader r(b);
        Field f;
        while (r.next(&f)) {
            if (f.wire != 2 || f.num < 1 || f.num > 4) continue;
            u64 iid = 0;
            if (f.num == 4) {
                const std::string place = source_of(f.bytes, &iid);
                s.places[iid] = place;
                continue;
            }
            std::string_view name;
            Reader q(f.bytes);
            Field g;
            while (q.next(&g)) {
                if (g.num == 1) iid = g.v;
                else if (g.num == 2) name = g.bytes;
            }
            (f.num == 1 ? s.cats : f.num == 2 ? s.names : s.ann)[iid] = std::string(name);
        }
    }

    void read_desc(std::string_view b) {
        u64 uuid = 0;
        Desc d;
        Reader r(b);
        Field f;
        std::string static_name;
        while (r.next(&f)) {
            switch (f.num) {
                case 1: uuid = f.v; break;
                case 5: d.parent = f.v; break;
                case 2: d.name = std::string(f.bytes); break;
                case 10: static_name = std::string(f.bytes); break;
                case 8: d.counter = true; break;
                case 3: {  // ProcessDescriptor: pid 1, cmdline 2, process_name 6
                    d.process = true;
                    std::string cmd, pname;
                    Reader q(f.bytes);
                    Field g;
                    while (q.next(&g)) {
                        if (g.num == 1) d.pid = g.v;
                        else if (g.num == 6) pname = std::string(g.bytes);
                        else if (g.num == 2 && cmd.empty()) cmd = std::string(g.bytes);
                    }
                    if (d.name.empty()) d.name = (pname.empty() ? cmd : pname);
                    break;
                }
                case 4: {  // ThreadDescriptor: pid 1, tid 2, thread_name 5
                    d.thread = true;
                    Reader q(f.bytes);
                    Field g;
                    while (q.next(&g)) {
                        if (g.num == 1) d.pid = g.v;
                        else if (g.num == 2) d.tid = g.v;
                        else if (g.num == 5 && d.name.empty()) d.name = std::string(g.bytes);
                    }
                    break;
                }
                default: break;
            }
        }
        if (d.name.empty()) d.name = static_name;
        if (!uuid) return;
        Desc& had = descs[uuid];
        if (had.name.empty() || !d.name.empty()) had = d;  // (a later one says more: keep what it says)
    }

    void read_event(Seq& s, std::string_view b, u64 t) {
        Ev e;
        e.t = t;
        e.track = s.default_track;
        bool has_track = false;
        Reader r(b);
        Field f;
        while (r.next(&f)) {
            switch (f.num) {
                case 9: e.type = static_cast<u8>(f.v); break;
                case 11: e.track = f.v, has_track = true; break;
                case 10: if (auto it = s.names.find(f.v); it != s.names.end()) e.name = it->second; break;
                case 23: e.name = std::string(f.bytes); break;
                case 3: each_number(f, [&](u64 v) { if (auto it = s.cats.find(v); it != s.cats.end() && e.cat.empty()) e.cat = it->second; }); break;
                case 22: if (e.cat.empty()) e.cat = std::string(f.bytes); break;
                case 30: e.value = static_cast<double>(static_cast<i64>(f.v)); break;
                case 44: e.value = as_double(f.v); break;
                case 47:
                case 36:
                case 48: each_number(f, [&](u64 v) { if (!e.flow) e.flow = v; }); break;
                case 4: annotation(s, f.bytes, &e.args); break;
                case 33: {
                    u64 iid = 0;
                    e.place = source_of(f.bytes, &iid);
                    break;
                }
                case 34: if (auto it = s.places.find(f.v); it != s.places.end()) e.place = it->second; break;
                default: break;
            }
        }
        (void)has_track;
        if (e.type == 0) return;
        events.push_back(std::move(e));
    }

    void annotation(Seq& s, std::string_view b, std::string* args) {
        // DebugAnnotation: name_iid 1 or name 10; bool 2, uint 3, int 4, double 5, string 6, pointer 7.
        std::string name, value;
        Reader r(b);
        Field f;
        while (r.next(&f)) {
            switch (f.num) {
                case 1: if (auto it = s.ann.find(f.v); it != s.ann.end()) name = it->second; break;
                case 10: name = std::string(f.bytes); break;
                case 2: value = f.v ? "true" : "false"; break;
                case 3: value = std::to_string(f.v); break;
                case 4: value = std::to_string(static_cast<i64>(f.v)); break;
                case 5: value = std::to_string(as_double(f.v)); break;
                case 6: value = std::string(f.bytes); break;
                case 7: {
                    char h[24];
                    std::snprintf(h, sizeof h, "0x%llx", static_cast<unsigned long long>(f.v));
                    value = h;
                    break;
                }
                default: break;
            }
        }
        if (name.empty() || name == "begin_ns" || name == "end_ns" || name == "delta_ns") return;
        if (args->size() > 400) return;
        if (!args->empty()) *args += " \xC2\xB7 ";
        *args += name + " " + value;
    }
};

}  // namespace

bool looks_like_perfetto(std::string_view head) {
    // A Trace's first field: packet (1), length-delimited: 0x0a, then a varint length, then a TracePacket's first key.
    if (head.size() < 3 || static_cast<u8>(head[0]) != 0x0a) return false;
    Reader r(head.substr(0, std::min<size_t>(head.size(), 4096)));
    Field f;
    return r.next(&f) && f.num == 1 && f.wire == 2;
}

bool read_perfetto_trace(std::string_view bytes, TraceIndex* out, TraceAbout* about, std::string* why) {
    Perfetto p;
    if (!p.trace(bytes) && p.events.empty()) return *why = "not a Perfetto trace (its packets could not be read)", false;
    about->kind = "Perfetto trace";
    // The tracks: those described, each under its parent; those only named by events, at the top.
    std::map<u64, u32> made;
    std::map<u64, std::vector<u64>> kids;
    std::map<u64, bool> has_events, has_counts;
    for (const Ev& e : p.events) (e.type == 4 ? has_counts : has_events)[e.track] = true;
    for (const auto& [uuid, d] : p.descs)
        if (d.parent && p.descs.contains(d.parent)) kids[d.parent].push_back(uuid);
    auto make = [&](u64 uuid, i32 parent) -> u32 {
        const auto d = p.descs.find(uuid);
        std::string name = d != p.descs.end() ? d->second.name : std::string();
        TraceKind kind = has_counts.contains(uuid) && !has_events.contains(uuid) ? TraceKind::kCounter : TraceKind::kThread;
        u32 order = static_cast<u32>(made.size()) + (kind == TraceKind::kCounter ? 1000000 : 0);
        if (d != p.descs.end()) {
            const Desc& x = d->second;
            if (x.counter) kind = TraceKind::kCounter, order += 1000000;
            else if (kids.contains(uuid) && !has_events.contains(uuid)) kind = TraceKind::kGroup;
            if (x.process) {
                if (about->program.empty()) about->program = x.name;
                name = (name.empty() ? std::string("Process") : name) + " " + std::to_string(x.pid);
            } else if (x.thread) {  // ("k": the program's name, as a thread's; its tid after it)
                name = name.empty() ? (x.pid == x.tid ? "Main thread " : "Thread ") + std::to_string(x.tid) : name + " " + std::to_string(x.tid);
            }
            while (!name.empty() && name.back() == ' ') name.pop_back();
        }
        if (name.empty()) name = "Track " + std::to_string(made.size() + 1);
        const u32 id = out->track(name, parent, kind, order);
        made[uuid] = id;
        return id;
    };
    // A track, made when first asked for, those it is under made before it.
    // (Tracks a file has under each other in a ring: the one that would
    // close it is at the top.)
    auto track = [&](u64 uuid) -> u32 {
        i32 parent = -1;
        std::vector<u64> above;
        std::set<u64> seen;
        for (u64 at = uuid;;) {
            if (const auto it = made.find(at); it != made.end()) {
                parent = static_cast<i32>(it->second);
                break;
            }
            if (!seen.insert(at).second) break;
            above.push_back(at);
            const auto d = p.descs.find(at);
            if (d == p.descs.end() || !d->second.parent || !p.descs.contains(d->second.parent)) break;
            at = d->second.parent;
        }
        for (const u64 at : above | std::views::reverse) parent = static_cast<i32>(make(at, parent));
        return static_cast<u32>(parent);
    };
    for (const auto& [uuid, d] : p.descs) track(uuid);  // (in their order: a parent before its children)
    // The events: begins matched with ends on their track, instants, counters.
    std::map<u64, std::vector<const Ev*>> open;
    u64 spans = 0;
    auto count = [&](const std::string& cat) {
        if (cat.find("api") != std::string::npos && cat.find("marker") == std::string::npos) ++about->api;
        else if (cat.find("kernel") != std::string::npos || cat.find("dispatch") != std::string::npos) ++about->dispatches;
        else if (cat.find("copy") != std::string::npos) ++about->copies;
        else if (cat.find("marker") != std::string::npos) ++about->markers;
        else ++spans;
    };
    for (const Ev& e : p.events) {
        switch (e.type) {
            case 1: open[e.track].push_back(&e); break;
            case 2: {
                auto& st = open[e.track];
                if (st.empty()) break;
                const Ev& b = *st.back();
                st.pop_back();
                out->span(track(e.track), b.t, std::max(b.t, e.t), b.name.empty() ? e.name : b.name, b.flow ? (1ull << 61) | (b.flow & ((1ull << 61) - 1)) : 0,
                          (b.cat.empty() ? std::string() : b.cat + (b.args.empty() ? "" : " \xC2\xB7 ")) + b.args);
                out->span_of(b.cat, b.place);
                count(b.cat);
                break;
            }
            case 3: out->instant(track(e.track), e.t, e.name); break;
            case 4: out->counter(track(e.track), e.t, e.value); break;
            default: break;
        }
    }
    about->spans = spans;
    out->finish();
    if (p.events.empty()) return *why = p.zstd ? "its packets are zstd-compressed, which blit doesn't read" : "no track events in it", false;
    return true;
}

}  // namespace blit

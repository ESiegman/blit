#include "wavewire.hpp"

#include <algorithm>

namespace blit {

namespace {

struct Out {
    std::string b;
    void u8(u8 v) { b.push_back(static_cast<char>(v)); }
    void u32(u32 v) {
        for (int k = 0; k < 4; ++k) b.push_back(static_cast<char>(v >> (8 * k)));
    }
    void u64(u64 v) {
        for (int k = 0; k < 8; ++k) b.push_back(static_cast<char>(v >> (8 * k)));
    }
    void str(std::string_view s) {
        u32(static_cast<blit::u32>(s.size()));
        b.append(s);
    }
    void list(const std::vector<blit::u64>& v) {
        u64(v.size());
        for (const blit::u64 x : v) u64(x);
    }
    void ids(const std::vector<blit::u32>& v) {
        u32(static_cast<blit::u32>(v.size()));
        for (const blit::u32 x : v) u32(x);
    }
};

struct In {
    std::string_view s;
    bool ok = true;
    bool take(size_t n) { return ok = ok && s.size() >= n; }
    blit::u8 u8() {
        if (!take(1)) return 0;
        const blit::u8 v = static_cast<blit::u8>(s[0]);
        s.remove_prefix(1);
        return v;
    }
    blit::u32 u32() {
        if (!take(4)) return 0;
        blit::u32 v = 0;
        for (int k = 0; k < 4; ++k) v |= static_cast<blit::u32>(static_cast<blit::u8>(s[static_cast<size_t>(k)])) << (8 * k);
        s.remove_prefix(4);
        return v;
    }
    blit::u64 u64() {
        if (!take(8)) return 0;
        blit::u64 v = 0;
        for (int k = 0; k < 8; ++k) v |= static_cast<blit::u64>(static_cast<blit::u8>(s[static_cast<size_t>(k)])) << (8 * k);
        s.remove_prefix(8);
        return v;
    }
    std::string str() {
        const blit::u32 n = u32();
        if (!take(n)) return {};
        std::string v(s.substr(0, n));
        s.remove_prefix(n);
        return v;
    }
    // A count of things of at least `each` bytes: no more than there is room for.
    blit::u64 count(blit::u64 n, size_t each) {
        if (n > s.size() / std::max<size_t>(each, 1)) ok = false;
        return ok ? n : 0;
    }
    std::vector<blit::u64> list() {
        std::vector<blit::u64> v(static_cast<size_t>(count(u64(), 8)));
        for (blit::u64& x : v) x = u64();
        return v;
    }
    std::vector<blit::u32> ids() {
        std::vector<blit::u32> v(static_cast<size_t>(count(u32(), 4)));
        for (blit::u32& x : v) x = u32();
        return v;
    }
};

}  // namespace

namespace {

bool encode(const Wave& w, const std::function<bool(std::string_view)>& put, bool lanes_empty) {
    Out o;
    o.b.append(kWaveWireMagic);
    o.u32(static_cast<u32>(w.scopes.size()));
    for (const WaveScope& s : w.scopes) {
        o.str(s.name);
        o.u8(static_cast<u8>(s.kind));
        o.u32(s.parent);
        o.ids(s.scopes);
        o.ids(s.vars);
    }
    o.u32(static_cast<u32>(w.vars.size()));
    for (const WaveVar& v : w.vars) {
        o.str(v.name);
        o.str(v.code);
        o.u32(v.scope), o.u32(v.lane);
        o.u8(static_cast<u8>(v.kind)), o.u8(static_cast<u8>(v.radix));
        o.u32(v.width);
        o.u8(v.ranged);
        o.u32(static_cast<u32>(v.msb)), o.u32(static_cast<u32>(v.lsb));
        o.u32(v.names), o.u32(v.src), o.u32(v.line);
    }
    o.u32(static_cast<u32>(w.names.size()));
    for (const auto& table : w.names) {
        o.u32(static_cast<u32>(table.size()));
        for (const auto& [value, name] : table) o.u64(value), o.str(name);
    }
    o.u32(static_cast<u32>(w.sources.size()));
    for (const std::string& s : w.sources) o.str(s);
    o.u32(w.unit_mult), o.u32(static_cast<u32>(w.unit_exp)), o.u8(w.unit_given);
    o.u64(w.start), o.u64(w.end);
    o.u8(w.samples);
    o.list(w.triggers), o.list(w.windows);
    o.u64(w.off.size());
    for (const auto& [a, b] : w.off) o.u64(a), o.u64(b);
    o.str(w.date), o.str(w.version), o.str(w.error);
    o.u32(static_cast<u32>(w.notes.size()));
    for (const std::string& n : w.notes) o.str(n);
    o.u64(w.changes);
    o.u64(w.lanes.size());
    for (const Lane& l : w.lanes) {
        if (lanes_empty) Lane(l.kind(), l.width()).encode(&o.b);
        else l.encode(&o.b);
        if (o.b.size() >= (1u << 20)) {
            if (!put(o.b)) return false;
            o.b.clear();
        }
    }
    return o.b.empty() || put(o.b);
}

// How far a dump is read: after the header, and with each answer of lanes.
void encode_state(const Wave& w, Out& o) {
    o.u64(w.start), o.u64(w.end), o.u64(w.reached), o.u64(w.changes);
    o.u8(w.header), o.u8(w.done), o.u8(w.settled), o.u8(w.writing);
    o.str(w.error);
    o.u32(static_cast<u32>(w.notes.size()));
    for (const std::string& n : w.notes) o.str(n);
    o.list(w.triggers), o.list(w.windows);
    o.u64(w.off.size());
    for (const auto& [a, b] : w.off) o.u64(a), o.u64(b);
}

bool decode_state(In& in, Wave* w) {
    const u64 start = in.u64(), end = in.u64(), reached = in.u64(), changes = in.u64();
    const bool header = in.u8(), done = in.u8(), settled = in.u8(), writing = in.u8();
    std::string error = in.str();
    std::vector<std::string> notes(static_cast<size_t>(in.count(in.u32(), 4)));
    for (std::string& n : notes) n = in.str();
    std::vector<u64> triggers = in.list(), windows = in.list();
    std::vector<std::pair<u64, u64>> off(static_cast<size_t>(in.count(in.u64(), 16)));
    for (auto& [a, b] : off) a = in.u64(), b = in.u64();
    if (!in.ok) return false;
    w->start = start, w->end = end, w->reached = reached, w->changes = changes;
    w->header = header, w->done = done, w->settled = settled, w->writing = writing;
    w->error = std::move(error), w->notes = std::move(notes);
    w->triggers = std::move(triggers), w->windows = std::move(windows), w->off = std::move(off);
    return true;
}

}  // namespace

bool wave_encode(const Wave& w, const std::function<bool(std::string_view)>& put) { return encode(w, put, false); }

bool wave_encode_header(const Wave& w, std::string* out) {
    out->clear();
    if (!encode(w, [&](std::string_view piece) { return out->append(piece), true; }, true)) return false;
    Out o;
    encode_state(w, o);
    out->append(o.b);
    return true;
}

namespace {

bool decode_wave(In& in, bool first, Wave* into, std::string* why) {  // (first: BLITWAV1)
    Wave w;
    w.scopes.resize(static_cast<size_t>(in.count(in.u32(), 13)));
    for (WaveScope& s : w.scopes) {
        s.name = in.str();
        s.kind = static_cast<ScopeKind>(std::min<u8>(in.u8(), static_cast<u8>(ScopeKind::kOther)));
        s.parent = in.u32();
        s.scopes = in.ids();
        s.vars = in.ids();
    }
    w.vars.resize(static_cast<size_t>(in.count(in.u32(), first ? 31 : 43)));
    for (WaveVar& v : w.vars) {
        v.name = in.str();
        v.code = in.str();
        v.scope = in.u32(), v.lane = in.u32();
        v.kind = static_cast<VarKind>(std::min<u8>(in.u8(), static_cast<u8>(VarKind::kOther)));
        v.radix = static_cast<DumpRadix>(std::min<u8>(in.u8(), static_cast<u8>(DumpRadix::kAscii)));
        v.width = in.u32();
        v.ranged = in.u8() != 0;
        v.msb = static_cast<i32>(in.u32()), v.lsb = static_cast<i32>(in.u32());
        if (!first) v.names = in.u32(), v.src = in.u32(), v.line = in.u32();
    }
    if (!first) {
        w.names.resize(static_cast<size_t>(in.count(in.u32(), 4)));
        for (auto& table : w.names) {
            table.resize(static_cast<size_t>(in.count(in.u32(), 12)));
            for (auto& [value, name] : table) value = in.u64(), name = in.str();
        }
        w.sources.resize(static_cast<size_t>(in.count(in.u32(), 4)));
        for (std::string& s : w.sources) s = in.str();
    }
    w.unit_mult = in.u32(), w.unit_exp = static_cast<i32>(in.u32()), w.unit_given = in.u8() != 0;
    w.start = in.u64(), w.end = in.u64();
    w.samples = in.u8() != 0;
    w.triggers = in.list(), w.windows = in.list();
    w.off.resize(static_cast<size_t>(in.count(in.u64(), 16)));
    for (auto& [a, b] : w.off) a = in.u64(), b = in.u64();
    w.date = in.str(), w.version = in.str(), w.error = in.str();
    w.notes.resize(static_cast<size_t>(in.count(in.u32(), 4)));
    for (std::string& n : w.notes) n = in.str();
    w.changes = in.u64();
    w.lanes.resize(static_cast<size_t>(in.count(in.u64(), 41)));
    for (Lane& l : w.lanes)
        if (in.ok && !l.decode(&in.s)) in.ok = false;
    if (!in.ok) return *why = "the waves blit's agent sent are cut short or damaged", false;
    // (Every number that names another thing names one that is there.)
    const size_t ns = w.scopes.size(), nv = w.vars.size(), nl = w.lanes.size();
    if (w.unit_mult == 0) return *why = "the waves blit's agent sent are damaged", false;  // (times are divided by it)
    if (ns == 0) return *why = "the waves blit's agent sent have no root scope", false;
    for (const WaveScope& s : w.scopes) {
        if (s.parent >= ns) return *why = "the waves blit's agent sent are damaged", false;
        for (const u32 k : s.scopes)
            if (k >= ns) return *why = "the waves blit's agent sent are damaged", false;
        for (const u32 k : s.vars)
            if (k >= nv) return *why = "the waves blit's agent sent are damaged", false;
    }
    // (A variable of another width than its lane's is an alias declared so in the dump, which its reader notes and keeps.)
    for (const WaveVar& v : w.vars)
        if (v.scope >= ns || v.lane >= nl || v.names > w.names.size() || v.src > w.sources.size())
            return *why = "the waves blit's agent sent are damaged", false;
    into->scopes = std::move(w.scopes);
    into->vars = std::move(w.vars);
    into->lanes = std::move(w.lanes);
    into->names = std::move(w.names), into->sources = std::move(w.sources);
    into->unit_mult = w.unit_mult, into->unit_exp = w.unit_exp, into->unit_given = w.unit_given;
    into->start = w.start, into->end = w.end;
    into->samples = w.samples;
    into->triggers = std::move(w.triggers), into->windows = std::move(w.windows);
    into->off = std::move(w.off);
    into->date = std::move(w.date), into->version = std::move(w.version), into->error = std::move(w.error);
    into->notes = std::move(w.notes);
    into->changes = w.changes;
    into->reached = into->end;
    into->header = into->done = true;
    into->settled = into->writing = false;
    return true;
}

}  // namespace

bool wave_decode(std::string_view bytes, Wave* into, std::string* why) {
    if (!is_wave_wire(bytes)) return *why = "not the waves blit's agent sends", false;
    In in{bytes.substr(kWaveWireMagic.size())};
    return decode_wave(in, bytes.starts_with(kWaveWireMagic1), into, why);
}

bool wave_decode_header(std::string_view bytes, Wave* into, std::string* why) {
    if (!is_wave_wire(bytes)) return *why = "not the waves blit's agent sends", false;
    In in{bytes.substr(kWaveWireMagic.size())};
    if (!decode_wave(in, bytes.starts_with(kWaveWireMagic1), into, why)) return false;
    if (!decode_state(in, into)) return *why = "the waves blit's agent sent are cut short or damaged", false;
    into->absent.assign(into->lanes.size(), 1);
    return true;
}

void wave_encode_lanes(const Wave& w, const std::vector<std::pair<u32, u64>>& ask, size_t most, std::string* out) {
    Out o;
    o.b.append(kWaveLanesMagic);
    encode_state(w, o);
    const u64 at = o.b.size();
    o.u32(0);  // (how many: filled in below)
    u32 n = 0;
    for (const auto& [lane, from] : ask) {
        if (lane >= w.lanes.size()) continue;
        if (n && o.b.size() >= most) break;
        const Lane& l = w.lanes[lane];
        // (Changes before `reached` are settled; those at it may still be
        // put back or changed, unless the dump is read to its end.)
        const u64 to = w.done ? l.size() : l.count_before(w.reached);
        o.u32(lane), o.u64(from);
        l.slice(from, std::max(from, to)).encode(&o.b);
        ++n;
    }
    for (int k = 0; k < 4; ++k) o.b[at + static_cast<size_t>(k)] = static_cast<char>(n >> (8 * k));
    *out = std::move(o.b);
}

bool wave_decode_lanes(std::string_view bytes, Wave* into, std::vector<u32>* got, Wave* there, std::string* why) {
    if (!bytes.starts_with(kWaveLanesMagic)) return *why = "not the lanes blit's agent sends", false;
    In in{bytes.substr(kWaveLanesMagic.size())};
    if (!decode_state(in, there)) return *why = "the lanes blit's agent sent are cut short or damaged", false;
    const u32 n = static_cast<u32>(in.count(in.u32(), 12));
    for (u32 k = 0; k < n && in.ok; ++k) {
        const u32 lane = in.u32();
        const u64 from = in.u64();
        Lane l;
        if (!in.ok || !l.decode(&in.s)) return *why = "the lanes blit's agent sent are cut short or damaged", false;
        if (lane >= into->lanes.size()) return *why = "the lanes blit's agent sent are damaged", false;
        Lane& mine = into->lanes[lane];
        const bool absent = lane < into->absent.size() && into->absent[lane];
        if (l.kind() != mine.kind() || l.width() != mine.width()) return *why = "the lanes blit's agent sent are damaged", false;
        if (absent ? from != 0 : from != mine.size()) continue;  // (not after what is here: asked again)
        if (absent) {
            mine = std::move(l);
            into->absent[lane] = 0;
        } else {
            mine.append(std::move(l));
        }
        got->push_back(lane);
    }
    if (!in.ok) return *why = "the lanes blit's agent sent are cut short or damaged", false;
    return true;
}

}  // namespace blit

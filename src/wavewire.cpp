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

bool wave_encode(const Wave& w, const std::function<bool(std::string_view)>& put) {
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
    }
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
        l.encode(&o.b);
        if (o.b.size() >= (1u << 20)) {
            if (!put(o.b)) return false;
            o.b.clear();
        }
    }
    return o.b.empty() || put(o.b);
}

bool wave_decode(std::string_view bytes, Wave* into, std::string* why) {
    if (!is_wave_wire(bytes)) return *why = "not the waves blit's agent sends", false;
    In in{bytes.substr(kWaveWireMagic.size())};
    Wave w;
    w.scopes.resize(static_cast<size_t>(in.count(in.u32(), 13)));
    for (WaveScope& s : w.scopes) {
        s.name = in.str();
        s.kind = static_cast<ScopeKind>(std::min<u8>(in.u8(), static_cast<u8>(ScopeKind::kOther)));
        s.parent = in.u32();
        s.scopes = in.ids();
        s.vars = in.ids();
    }
    w.vars.resize(static_cast<size_t>(in.count(in.u32(), 31)));
    for (WaveVar& v : w.vars) {
        v.name = in.str();
        v.code = in.str();
        v.scope = in.u32(), v.lane = in.u32();
        v.kind = static_cast<VarKind>(std::min<u8>(in.u8(), static_cast<u8>(VarKind::kOther)));
        v.radix = static_cast<DumpRadix>(std::min<u8>(in.u8(), static_cast<u8>(DumpRadix::kAscii)));
        v.width = in.u32();
        v.ranged = in.u8() != 0;
        v.msb = static_cast<i32>(in.u32()), v.lsb = static_cast<i32>(in.u32());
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
    if (ns == 0) return *why = "the waves blit's agent sent have no root scope", false;
    for (const WaveScope& s : w.scopes) {
        if (s.parent >= ns) return *why = "the waves blit's agent sent are damaged", false;
        for (const u32 k : s.scopes)
            if (k >= ns) return *why = "the waves blit's agent sent are damaged", false;
        for (const u32 k : s.vars)
            if (k >= nv) return *why = "the waves blit's agent sent are damaged", false;
    }
    for (const WaveVar& v : w.vars)
        if (v.scope >= ns || v.lane >= nl || (w.lanes[v.lane].kind() == LaneKind::kBits && w.lanes[v.lane].width() != std::max<u32>(v.width, 1)))
            return *why = "the waves blit's agent sent are damaged", false;
    into->scopes = std::move(w.scopes);
    into->vars = std::move(w.vars);
    into->lanes = std::move(w.lanes);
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

}  // namespace blit

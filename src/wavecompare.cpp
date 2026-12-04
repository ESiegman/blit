#include "wavecompare.hpp"

#include <string>

namespace blit {

namespace {

// The value in force at t, as written ("" before the first change, or where the time would be before 0).
void value_at(const Lane& l, i64 t, const WaveFormat& f, std::string* out) {
    out->clear();
    if (t < 0) return;
    const u64 i = l.at(static_cast<u64>(t));
    if (i != ~0ull) wave_value(l, i, f, out);
}

}  // namespace

bool wave_differ_at(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 t) {
    thread_local std::string x, y;
    value_at(a, static_cast<i64>(t), f, &x);
    value_at(b, static_cast<i64>(t) - offset, f, &y);
    return x != y;
}

bool wave_lanes_differ(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f) {
    if (a.size() != b.size() || a.kind() != b.kind() || a.width() != b.width()) return true;
    std::string x, y;
    for (u64 i = 0; i < a.size(); ++i) {
        if (static_cast<i64>(a.time(i)) != static_cast<i64>(b.time(i)) + offset) return true;
        wave_value(a, i, f, &x);
        wave_value(b, i, f, &y);
        if (x != y) return true;
    }
    return false;
}

bool wave_next_difference(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 from, bool back, u64* out) {
    // The times either changes at, one after another: where a difference can start.
    auto next = [&](u64 t, u64* nt) {
        u64 ta = 0, tb = 0;
        const bool ha = a.next_change(t, &ta);
        bool hb = false;
        if (static_cast<i64>(t) - offset < 0) {  // (all of b is after t)
            hb = b.size() > 0;
            tb = hb ? b.time(0) : 0;
            hb = hb && static_cast<i64>(tb) + offset > static_cast<i64>(t);
        } else {
            hb = b.next_change(static_cast<u64>(static_cast<i64>(t) - offset), &tb);
        }
        const i64 sb = static_cast<i64>(tb) + offset;
        if (hb && sb < 0) hb = false;
        if (!ha && !hb) return false;
        *nt = !hb ? ta : !ha ? static_cast<u64>(sb) : std::min(ta, static_cast<u64>(sb));
        return true;
    };
    auto prev = [&](u64 t, u64* pt) {
        u64 ta = 0, tb = 0;
        const bool ha = a.prev_change(t, &ta);
        bool hb = false;
        if (static_cast<i64>(t) - offset > 0) {
            const u64 bt = static_cast<u64>(static_cast<i64>(t) - offset);
            hb = b.prev_change(bt, &tb) && static_cast<i64>(tb) + offset >= 0;
        }
        if (!ha && !hb) return false;
        const u64 sb = hb ? static_cast<u64>(static_cast<i64>(tb) + offset) : 0;
        *pt = !hb ? ta : !ha ? sb : std::max(ta, sb);
        return true;
    };
    auto starts = [&](u64 t) { return wave_differ_at(a, b, offset, f, t) && (t == 0 || !wave_differ_at(a, b, offset, f, t - 1)); };
    u64 t = from;
    for (u64 steps = 0, most = a.size() + b.size() + 2; steps < most; ++steps) {
        u64 nt = 0;
        if (!(back ? prev(t, &nt) : next(t, &nt))) return false;
        if (starts(nt)) {
            *out = nt;
            return true;
        }
        t = nt;
    }
    return false;
}

}  // namespace blit

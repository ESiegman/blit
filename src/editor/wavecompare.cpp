#include "wavecompare.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <utility>
#include <vector>

#include "wave.hpp"

namespace blit {

namespace {

// A lane's change times read one after another, a block's varints decoded
// once (Lane::time(i) decodes from its block's start each time).
struct Walk {
    const Lane& l;
    std::array<u64, Lane::kBlock> buf{};
    u64 base = 0, n = 0;
    u64 time(u64 i) {
        if (i < base || i >= base + n) base = i, n = l.times(i, buf);
        return buf[i - base];
    }
};

// Whether change i of a and change j of b (~0: none yet) are the same
// value in a row's format: the planes compared (one bit of them, for a
// bit's row), not the text, which every format writes from them alone.
bool same_value(const Lane& a, u64 i, const Lane& b, u64 j, const WaveFormat& f) {
    if ((i == ~0ull) != (j == ~0ull)) return false;
    if (i == ~0ull) return true;
    switch (a.kind()) {
        case LaneKind::kBits: {
            const u32 width = a.width();
            if (f.bit >= 0 || width == 1) {
                const u32 bit = f.bit >= 0 ? std::min<u32>(static_cast<u32>(f.bit), width - 1) : 0;
                return a.bits(i, bit, 1) == b.bits(j, bit, 1) && a.xz(i, bit, 1) == b.xz(j, bit, 1) && a.nine(i, bit, 1) == b.nine(j, bit, 1);
            }
            for (u32 at = 0; at < width; at += 64) {
                const u32 n = std::min<u32>(64, width - at);
                if (a.bits(i, at, n) != b.bits(j, at, n) || a.xz(i, at, n) != b.xz(j, at, n)) return false;
            }
            // (VHDL's U, W, -, L and H, written as such: two bits a bit, so 32 of them a word.)
            for (u32 at = 0; at < width && (a.has_nine() || b.has_nine()); at += 32) {
                const u32 n = std::min<u32>(32, width - at);
                if (a.nine(i, at, n) != b.nine(j, at, n)) return false;
            }
            return true;
        }
        case LaneKind::kReal: {
            const double x = a.real(i), y = b.real(j);
            return x == y || (x != x && y != y);  // (NaN written as NaN on both)
        }
        case LaneKind::kText: return a.text(i) == b.text(j);
        case LaneKind::kEvent: return true;
    }
    return true;
}

// Whether each signal a line names is in `w`, its changes read (`where`
// said before what is wrong): by its whole path, not one that ends as it does.
bool has_signals(const Wave& w, const WaveLine& l, const std::string& where, std::string* why) {
    for (const std::string_view key : {"out", "clk", "out_valid"}) {
        const std::string path = l.get(key);
        if (path.empty()) continue;
        std::vector<u32> vars;
        if (!wave_line_vars(w, l, key, &vars, why) || vars.size() != 1 || w.path(vars[0]) != path) return *why = path + " is not in " + where, false;
        if (const u32 lane = w.vars[vars[0]].lane; lane < w.absent.size() && w.absent[lane]) return *why = path + " has not been read in " + where + ": show its row there first", false;
    }
    return true;
}

// The change of b in force at time t of a's (~0: none, or t before b's start).
u64 b_at(const Lane& b, i64 offset, u64 t) {
    const i64 bt = static_cast<i64>(t) - offset;
    return bt < 0 ? ~0ull : b.at(static_cast<u64>(bt));
}

}  // namespace

bool wave_overlap(u64 a_start, u64 a_end, u64 b_start, u64 b_end, i64 offset, u64* lo, u64* hi) {
    const i64 l = std::max<i64>({0, static_cast<i64>(a_start), static_cast<i64>(b_start) + offset});
    const i64 h = std::min<i64>(static_cast<i64>(a_end), static_cast<i64>(b_end) + offset);
    if (h < l) return false;
    *lo = static_cast<u64>(l), *hi = static_cast<u64>(h);
    return true;
}

bool wave_differ_at(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 t) {
    if (a.kind() != b.kind() || a.width() != b.width()) return true;
    if (a.kind() == LaneKind::kEvent) {  // (an event at t in one and not the other)
        const u64 i = a.at(t), j = b_at(b, offset, t);
        const bool ea = i != ~0ull && a.time(i) == t, eb = j != ~0ull && static_cast<i64>(b.time(j)) + offset == static_cast<i64>(t);
        return ea != eb;
    }
    return !same_value(a, a.at(t), b, b_at(b, offset, t), f);
}

bool wave_lanes_differ(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 lo, u64 hi) {
    if (a.kind() != b.kind() || a.width() != b.width()) return true;
    if (hi < lo) return false;
    // The values in force at lo, then at each time either changes, to hi:
    // both lanes walked once, side by side. (An event is at its time alone:
    // those at lo are among the ones compared.)
    const bool events = a.kind() == LaneKind::kEvent;
    const i64 lo_b = static_cast<i64>(lo) - offset;
    u64 ia = events ? a.count_before(lo) : a.count_through(lo);
    u64 ib = lo_b < 0 ? 0 : events ? b.count_before(static_cast<u64>(lo_b)) : b.count_through(static_cast<u64>(lo_b));
    if (!events && !same_value(a, ia ? ia - 1 : ~0ull, b, ib ? ib - 1 : ~0ull, f)) return true;
    Walk wa{a}, wb{b};
    constexpr u64 kNone = std::numeric_limits<u64>::max();
    for (;;) {
        const u64 ta = ia < a.size() ? wa.time(ia) : kNone;
        const i64 sb = ib < b.size() ? static_cast<i64>(wb.time(ib)) + offset : -1;
        const u64 tb = sb < 0 ? kNone : static_cast<u64>(sb);
        const u64 t = std::min(ta, tb);
        if (t == kNone || t > hi) return false;
        bool ea = false, eb = false;
        while (ia < a.size() && wa.time(ia) == t) ++ia, ea = true;
        while (ib < b.size() && static_cast<i64>(wb.time(ib)) + offset == static_cast<i64>(t)) ++ib, eb = true;
        if (events ? ea != eb : !same_value(a, ia - 1, b, ib ? ib - 1 : ~0ull, f)) return true;
    }
}

bool wave_next_difference(const Lane& a, const Lane& b, i64 offset, const WaveFormat& f, u64 from, bool back, u64 lo, u64 hi, u64* out) {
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
    auto starts = [&](u64 t) { return wave_differ_at(a, b, offset, f, t) && (t == lo || t == 0 || !wave_differ_at(a, b, offset, f, t - 1)); };
    // (Only where both runs are: a run that ended sooner, a failing one, differs from nothing after its end.)
    if (!back && from < lo && lo <= hi && starts(lo)) return *out = lo, true;
    u64 t = from;
    for (u64 steps = 0, most = a.size() + b.size() + 2; steps < most; ++steps) {
        u64 nt = 0;
        if (!(back ? prev(t, &nt) : next(t, &nt))) break;
        if (back ? nt < lo : nt > hi) break;
        if (nt >= lo && nt <= hi && starts(nt)) {
            *out = nt;
            return true;
        }
        t = nt;
    }
    if (back && from > lo && lo <= hi && starts(lo)) return *out = lo, true;
    return false;
}

bool wave_run_compare(const Wave& w, const Wave& kept, const std::string& kept_name, const WaveLine& l, WaveRunCompared* out, std::string* why, const std::stop_token& stop) {
    *out = {};
    WaveModelTaken& t = out->taken;
    WaveModelTaken ref;
    u32 width = 0;  // (the wider of the two: 0, both reals)
    const auto wider = [&](const Wave& of, u32 var) {
        if (const Lane& lane = of.lanes[of.vars[var].lane]; lane.kind() == LaneKind::kBits) width = std::max(width, lane.width());
    };
    {
        std::shared_lock lock(w.mu);
        if (!has_signals(w, l, "this run", why) || !wave_model_take(w, l, &t, why, stop)) return false;
        wider(w, t.out_var);
    }
    {
        // (As many bits, or others: the same point and sign. Where this
        // run's is a real, the kept one's bits are read as the line says.)
        std::shared_lock lock(kept.mu);
        if (!has_signals(kept, l, kept_name, why)) return false;
        if (!wave_model_take(kept, l, &ref, why, stop, width ? &t.format : nullptr)) return *why = "in " + kept_name + ": " + *why, false;
        wider(kept, ref.out_var);
    }
    t.run = true, t.script = kept_name, t.cut |= ref.cut;
    if (!wave_model_compare(w, t, ref.out, l, &out->got, why, stop)) return false;
    if (width > 53 && t.format.radix != WaveRadix::kFloat) out->got.said += "; read to 53 bits of " + std::to_string(width);
    t.out = {}, t.from = {};
    return true;
}

WaveLine wave_run_guess(const Wave& w, i64 var, const WaveFormat& row) {
    WaveLine l = wave_model_guess(w, "kept", var, row);
    l.kind = WaveLine::kRun;
    std::erase_if(l.args, [](const auto& a) { return a.first == "in" || a.first == "in_valid" || a.first == "in_format"; });
    return l;
}

}  // namespace blit

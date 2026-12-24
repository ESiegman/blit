// A heap's map laid out and drawn (heapdraw.hpp).
#include "heapdraw.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>
#include <tuple>

#include "viridis.hpp"

namespace blit {

namespace {

// Told apart by those who see colours differently too, and none like the
// red of what grows; on a dark ground, and on a light one.
constexpr size_t kSlots = 7;
constexpr HeapInks::Rgb kDark[kSlots] = {{0.34f, 0.64f, 0.95f}, {0.95f, 0.72f, 0.25f}, {0.27f, 0.75f, 0.60f}, {0.72f, 0.55f, 0.93f}, {0.52f, 0.82f, 0.95f}, {0.80f, 0.80f, 0.42f}, {0.91f, 0.60f, 0.78f}};
constexpr HeapInks::Rgb kLight[kSlots] = {{0.10f, 0.42f, 0.78f}, {0.80f, 0.52f, 0.02f}, {0.00f, 0.52f, 0.38f}, {0.46f, 0.28f, 0.72f}, {0.12f, 0.58f, 0.74f}, {0.50f, 0.50f, 0.08f}, {0.74f, 0.32f, 0.54f}};
constexpr HeapInks::Rgb kGrowsDark{0.97f, 0.33f, 0.29f}, kGrowsLight{0.82f, 0.13f, 0.12f}, kRestDark{0.52f, 0.55f, 0.60f}, kRestLight{0.52f, 0.55f, 0.60f};

constexpr int kLeastRow = 8, kMostRow = 40;  // (pixels, times px)

int rows_of(u64 bytes, double row_bytes) { return std::max(1, static_cast<int>(std::ceil(static_cast<double>(bytes) / row_bytes))); }

int apart_rows(const HeapArena& a, int w) { return std::clamp(static_cast<int>(a.count * 4 / static_cast<size_t>(std::max(w, 1))) + 1, 1, 6); }

// Where a block is in its strip, from its start.
std::pair<u64, u64> span_of(const HeapView& v, const HeapStrip& s, size_t i) {
    const HeapArena& a = v.arenas[s.arena];
    const HeapBlock& b = v.blocks[a.first + i];
    if (a.apart) return {i ? s.ends[i - 1] : 0, s.ends[i]};
    return {b.at - a.lo, b.at - a.lo + b.size};
}

}  // namespace

void HeapInks::take(const HeapView& v) {
    // (A colour is given again only once who had it holds nothing: all of
    // them given out, those that come are grey.)
    std::array<bool, kSlots> used{};
    std::map<std::string_view, bool> here;
    for (const HeapGroup& g : v.groups)
        if (g.count) here[g.key] = true;
    std::erase_if(slots_, [&](const auto& s) { return !here.contains(s.first); });
    for (const auto& [_, slot] : slots_) used[slot] = true;
    for (const u32 i : heap_order(v)) {
        if (v.groups[i].growth.grows) continue;  // (red, for as long as it does)
        const auto free = std::ranges::find(used, false);
        if (free == used.end()) break;
        if (slots_.try_emplace(v.groups[i].key, static_cast<size_t>(free - used.begin())).second) *free = true;
    }
}

HeapInks::Rgb HeapInks::of(const HeapView& v, u32 group, bool dark) const {
    if (group >= v.groups.size()) return dark ? kRestDark : kRestLight;
    const HeapGroup& g = v.groups[group];
    if (g.growth.grows) return dark ? kGrowsDark : kGrowsLight;
    const auto i = slots_.find(g.key);
    return i == slots_.end() ? dark ? kRestDark : kRestLight : (dark ? kDark : kLight)[i->second];
}

HeapLayout heap_layout(const HeapView& v, const HeapAsk& ask) {
    HeapLayout l;
    int fixed = 0, apart = 0;
    size_t with_rows = 0;
    u64 most = 0;
    for (const HeapArena& a : v.arenas) {
        fixed += ask.label + 4 * ask.px;
        if (a.apart) apart += apart_rows(a, ask.w);
        else most = std::max(most, a.hi - a.lo), ++with_rows;
    }
    const auto rows_at = [&](int k) {
        i64 rows = apart;
        for (const HeapArena& a : v.arenas)
            if (!a.apart) rows += static_cast<i64>(std::ceil(std::ldexp(static_cast<double>(a.hi - a.lo), -k)));
        return std::max<i64>(rows, 1);
    };
    // The closest at which all of it is in the room, a row still high enough
    // to be looked at; zoomed, closer by that much.
    const int room = std::max(ask.h - fixed, 0), least = kLeastRow * ask.px;
    int k = 6;
    while (k < 62 && rows_at(k) * least > room && rows_at(k) > static_cast<i64>(with_rows) + apart) ++k;
    k = std::max(6, k - ask.zoom);
    l.row_bytes = 1ull << k;
    l.row = std::clamp(static_cast<int>(std::min<i64>(room / rows_at(k), kMostRow * ask.px)), (ask.zoom ? 2 : 1) * least, kMostRow * ask.px);
    int y = 0;
    for (size_t i = 0; i < v.arenas.size(); ++i) {
        const HeapArena& a = v.arenas[i];
        HeapStrip s;
        s.arena = i, s.y = y + ask.label;
        if (a.apart) {
            s.ends.reserve(a.count);
            for (size_t b = 0; b < a.count; ++b) s.bytes += v.blocks[a.first + b].size, s.ends.push_back(s.bytes);
            s.rows = apart_rows(a, ask.w);
            s.row_bytes = std::max(1.0, static_cast<double>(s.bytes) / s.rows);
        } else {
            s.bytes = a.hi - a.lo, s.row_bytes = static_cast<double>(l.row_bytes);
            s.rows = rows_of(s.bytes, s.row_bytes);
        }
        y = s.y + s.rows * l.row + 4 * ask.px;
        l.strips.push_back(std::move(s));
    }
    l.height = y;
    return l;
}

float heap_age(const HeapView& v, u64 born) {
    // (By tenfolds: what is a second old and what is a minute old are both told from what is new.)
    const double all = std::max<double>(static_cast<double>(v.now), 1000), age = born < v.now ? static_cast<double>(v.now - born) : 0;
    return static_cast<float>(std::clamp(std::log10(1 + age / 10) / std::log10(1 + all / 10), 0.0, 1.0));
}

u64 heap_age_ms(const HeapView& v, float age) {
    const double all = std::max<double>(static_cast<double>(v.now), 1000);
    return static_cast<u64>(10 * (std::pow(1 + all / 10, static_cast<double>(age)) - 1));
}

std::vector<u8> heap_draw(const HeapView& v, const HeapLayout& l, const HeapAsk& ask, const HeapInks& inks, int top) {
    using Rgb = HeapInks::Rgb;
    const auto mix = [](const Rgb& a, const Rgb& b, float t) { return Rgb{std::lerp(a[0], b[0], t), std::lerp(a[1], b[1], t), std::lerp(a[2], b[2], t)}; };
    std::vector<u8> out(static_cast<size_t>(ask.w) * static_cast<size_t>(ask.h) * 4);
    std::vector<Rgb> ink;
    for (u32 g = 0; g <= v.groups.size(); ++g) ink.push_back(inks.of(v, g, ask.dark));
    const Rgb own = mix(ask.hole, ink.back(), 0.45f);  // (the allocator's own words between blocks)
    const auto colour = [&](const HeapBlock& b) {
        const size_t g = std::min<size_t>(b.group, v.groups.size());
        Rgb c = ink[g];
        if (ask.ages) viridis(1 - heap_age(v, b.born), c.data());
        return ask.picked >= 0 && static_cast<size_t>(ask.picked) != g ? mix(ask.hole, c, 0.22f) : c;
    };
    const size_t w = static_cast<size_t>(ask.w);
    std::vector<float> sum(w * 3), cov(w);
    for (const HeapStrip& s : l.strips) {
        const HeapArena& a = v.arenas[s.arena];
        const int first = std::clamp((top - s.y) / std::max(l.row, 1), 0, s.rows);
        const u64 from = static_cast<u64>(first * s.row_bytes);
        // The first block that reaches into the first row on show.
        size_t at = 0;
        for (size_t n = a.count; n > 0;) {
            const size_t half = n / 2;
            if (span_of(v, s, at + half).second <= from) at += half + 1, n -= half + 1;
            else n = half;
        }
        for (int r = first; r < s.rows; ++r) {
            const int y = s.y + r * l.row - top;
            if (y >= ask.h) break;
            const double lo = r * s.row_bytes, scale = ask.w / s.row_bytes, end = std::min((static_cast<double>(s.bytes) - lo) * scale, static_cast<double>(w));
            std::ranges::fill(sum, 0.0f), std::ranges::fill(cov, 0.0f);
            const auto put = [&](double x0, double x1, const Rgb& c) {
                x0 = std::max(x0, 0.0), x1 = std::min(x1, static_cast<double>(w));
                for (size_t x = static_cast<size_t>(x0); x < w && static_cast<double>(x) < x1; ++x) {
                    const float part = static_cast<float>(std::min(x1, static_cast<double>(x + 1)) - std::max(x0, static_cast<double>(x)));
                    cov[x] += part;
                    for (size_t k = 0; k < 3; ++k) sum[x * 3 + k] += part * c[k];
                }
            };
            const double line = ask.px;
            for (size_t i = at; i < a.count; ++i) {
                const auto [b0, b1] = span_of(v, s, i);
                const double x0 = (static_cast<double>(b0) - lo) * scale, x1 = (static_cast<double>(b1) - lo) * scale;
                if (x0 >= static_cast<double>(w)) break;
                if (x1 <= 0) {
                    ++at;
                    continue;
                }
                const Rgb c = colour(v.blocks[a.first + i]);
                // (A line at the end of each that is wide enough to have one.)
                const bool edge = x1 - x0 >= 4 * line;
                put(x0, edge ? x1 - line : x1, c);
                if (edge) put(x1 - line, x1, mix(c, ask.hole, 0.6f));
                if (!a.apart) {
                    const u64 next = i + 1 < a.count ? span_of(v, s, i + 1).first : s.bytes;
                    if (next > b1 && next - b1 <= a.gap) put(x1, (static_cast<double>(next) - lo) * scale, own);
                }
            }
            const int high = std::max(l.row - ask.px, 1);  // (a line between rows)
            for (int py = std::max(y, 0); py < std::min(y + high, ask.h); ++py) {
                u8* p = out.data() + static_cast<size_t>(py) * w * 4;
                for (size_t x = 0; x < w && static_cast<double>(x) < end; ++x, p += 4) {
                    const float c = std::min(cov[x], 1.0f), over = std::max(cov[x], 1.0f);
                    for (size_t k = 0; k < 3; ++k) p[k] = static_cast<u8>(std::lround(255 * std::clamp(sum[x * 3 + k] / over + ask.hole[k] * (1 - c), 0.0f, 1.0f)));
                    p[3] = 255;
                }
            }
        }
    }
    return out;
}

bool heap_hit(const HeapView& v, const HeapLayout& l, int w, int x, int y, HeapSpot* out) {
    if (x < 0 || x >= w) return false;
    for (const HeapStrip& s : l.strips) {
        if (y < s.y || y >= s.y + s.rows * l.row) continue;
        const u64 at = static_cast<u64>(((y - s.y) / l.row + (x + 0.5) / w) * s.row_bytes);
        if (at >= s.bytes) return false;
        const HeapArena& a = v.arenas[s.arena];
        if (a.apart) {
            const size_t i = static_cast<size_t>(std::ranges::upper_bound(s.ends, at) - s.ends.begin());
            if (i >= a.count) return false;
            const HeapBlock& b = v.blocks[a.first + i];
            *out = {&b, b.at, b.at + b.size, heap_data(a, b)};
            return true;
        }
        *out = heap_at(v, a, a.lo + at);
        // (Of those a pixel has, the one it shows the most of; one beside
        // its middle too, where that is between two.)
        const u64 half = static_cast<u64>(s.row_bytes / w / 2), from = a.lo + (at > half ? at - half : 0), to = a.lo + std::min(at + half, s.bytes - 1) + 1;
        const auto shown = [&](const HeapBlock& b) { return std::min(to, b.at + b.size) - std::max(from, b.at); };
        u64 most = out->block ? shown(*out->block) : 0;
        const auto blocks = std::span(v.blocks).subspan(a.first, a.count);
        auto i = std::ranges::upper_bound(blocks, from, {}, &HeapBlock::at);
        if (i != blocks.begin() && std::prev(i)->at + std::prev(i)->size > from) --i;
        for (; i != blocks.end() && i->at < to; ++i)
            if (const u64 n = shown(*i); n > most) most = n, *out = {&*i, i->at, i->at + i->size, heap_data(a, *i)};
        return true;
    }
    return false;
}

std::vector<HeapRect> heap_rects(const HeapView& v, const HeapLayout& l, int w, u64 lo, u64 hi) {
    std::vector<HeapRect> out;
    for (const HeapStrip& s : l.strips) {
        const HeapArena& a = v.arenas[s.arena];
        u64 from = lo - a.lo, to = hi - a.lo;
        if (lo < a.lo || lo >= a.hi) continue;
        if (a.apart) {
            const auto b = v.blocks.begin() + static_cast<std::ptrdiff_t>(a.first), e = b + static_cast<std::ptrdiff_t>(a.count);
            const auto i = std::ranges::lower_bound(b, e, lo, {}, &HeapBlock::at);
            if (i == e || i->at != lo) continue;
            std::tie(from, to) = span_of(v, s, static_cast<size_t>(i - b));
        }
        for (int r = static_cast<int>(static_cast<double>(from) / s.row_bytes); r < s.rows && r * s.row_bytes < static_cast<double>(to); ++r) {
            const double x0 = std::max((static_cast<double>(from) / s.row_bytes - r) * w, 0.0), x1 = std::min((static_cast<double>(to) / s.row_bytes - r) * w, static_cast<double>(w));
            const int x = static_cast<int>(x0);
            out.push_back({x, s.y + r * l.row, std::max(static_cast<int>(std::ceil(x1)) - x, 1), l.row});
        }
        break;
    }
    return out;
}

}  // namespace blit

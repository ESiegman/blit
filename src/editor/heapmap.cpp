// A heap as a map (heapmap.hpp): blocks put into arenas, holes measured,
// groups followed from read to read, and all of it in words.
#include "heapmap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";

std::string counted(u64 n, const char* one, const char* many) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s + " " + (n == 1 ? one : many);
}

std::string hex_of(u64 x) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(x));
    return b;
}

std::string right(std::string s, size_t w) { return s.size() < w ? std::string(w - s.size(), ' ') + s : s; }

}  // namespace

void heap_arrange(HeapView* v) {
    std::ranges::sort(v->blocks, [](const HeapBlock& a, const HeapBlock& b) { return a.at != b.at ? a.at < b.at : a.born > b.born; });
    // (Read as they changed, one freed can still be there under another handed
    // out since in its place: the younger is the one that is.)
    std::vector<HeapBlock> kept;
    kept.reserve(v->blocks.size());
    for (const HeapBlock& b : v->blocks) {
        if (!b.size) continue;
        while (!kept.empty() && kept.back().at + kept.back().size > b.at && kept.back().born < b.born) kept.pop_back();
        if (!kept.empty() && kept.back().at + kept.back().size > b.at) continue;
        kept.push_back(b);
    }
    v->blocks = std::move(kept);

    std::ranges::sort(v->arenas, {}, &HeapArena::lo);
    std::vector<HeapBlock> outside;
    std::vector<HeapBlock> inside;
    inside.reserve(v->blocks.size());
    size_t next = 0;
    for (HeapArena& a : v->arenas) {
        for (; next < v->blocks.size() && v->blocks[next].at < a.lo; ++next) outside.push_back(v->blocks[next]);
        a.first = inside.size(), a.used = a.free = a.largest = 0, a.holes = 0;
        u64 at = a.lo;
        const auto hole = [&](u64 lo, u64 hi) {
            if (hi <= lo) return;
            if (hi - lo <= (lo == a.lo ? std::max(a.gap, a.head) : a.gap)) return void(a.used += hi - lo);
            a.free += hi - lo, a.largest = std::max(a.largest, hi - lo), ++a.holes;
        };
        for (; next < v->blocks.size() && v->blocks[next].at < a.hi; ++next) {
            const HeapBlock& b = v->blocks[next];
            hole(at, b.at);
            a.used += b.size, at = b.at + b.size;
            a.hi = std::max(a.hi, at);  // (it grew since its bounds were read)
            inside.push_back(b);
        }
        hole(at, a.hi);
        a.count = inside.size() - a.first;
    }
    outside.insert(outside.end(), v->blocks.begin() + static_cast<std::ptrdiff_t>(next), v->blocks.end());
    if (!outside.empty()) {
        HeapArena a{.name = "Blocks with memory of their own", .lo = outside.front().at, .hi = outside.back().at + outside.back().size, .apart = true};
        a.first = inside.size(), a.count = outside.size();
        for (const HeapBlock& b : outside) a.used += b.size;
        inside.insert(inside.end(), outside.begin(), outside.end());
        v->arenas.push_back(std::move(a));
    }
    v->blocks = std::move(inside);

    v->bytes = 0;
    for (HeapGroup& g : v->groups) g.count = g.bytes = 0;
    for (const HeapBlock& b : v->blocks) {
        const u64 n = b.asked ? b.asked : b.size;
        v->bytes += n;
        if (b.group < v->groups.size()) ++v->groups[b.group].count, v->groups[b.group].bytes += n;
    }
    v->most = std::max(v->most, v->bytes);
}

HeapSpot heap_at(const HeapView& v, const HeapArena& a, u64 addr) {
    const auto from = v.blocks.begin() + static_cast<std::ptrdiff_t>(a.first), to = from + static_cast<std::ptrdiff_t>(a.count);
    const auto after = std::ranges::upper_bound(from, to, addr, {}, &HeapBlock::at);
    HeapSpot s{.lo = a.lo, .hi = after == to ? a.hi : after->at};
    if (after != from) {
        const HeapBlock& b = *std::prev(after);
        if (addr < b.at + b.size) return {&b, b.at, b.at + b.size, heap_data(a, b)};
        s.lo = b.at + b.size;
    }
    return s;
}

// ---------------------------------------------------------------- over time

void HeapTrend::take(HeapView* v, bool ages) {
    ++turn_;
    if (ages) {
        std::map<u64, std::pair<u64, u64>> now;
        for (HeapBlock& b : v->blocks) {
            const auto was = blocks_.find(b.at);
            b.born = was != blocks_.end() && was->second.first == b.size ? was->second.second : v->now;
            now.emplace_hint(now.end(), b.at, std::pair(b.size, b.born));
        }
        blocks_ = std::move(now);
    }
    for (HeapGroup& g : v->groups) {
        Seen& seen = groups_[g.key];
        // (One not there at an earlier read held nothing then.)
        if (seen.at.empty() && turn_ > 1) seen.at.push_back({first_, 0, 0});
        seen.turn = turn_;
        if (seen.at.empty() || v->now > seen.at.back().ms) seen.at.push_back({v->now, g.bytes, g.count});
        else seen.at.back() = {seen.at.back().ms, g.bytes, g.count};
        if (seen.at.size() > kMost) {  // (every other one let go, the first and the last kept)
            std::vector<Sample> half;
            for (size_t i = 0; i < seen.at.size(); ++i)
                if (i % 2 == 0 || i + 1 == seen.at.size()) half.push_back(seen.at[i]);
            seen.at = std::move(half);
        }
        const std::vector<Sample>& s = seen.at;
        g.growth = {false, static_cast<i64>(s.back().bytes) - static_cast<i64>(s.front().bytes), static_cast<i64>(s.back().count) - static_cast<i64>(s.front().count), s.back().ms - s.front().ms};
        // It grows: more in at least three steps, one of them in the last
        // third, and never a tenth below what it had reached.
        size_t rises = 0, last_rise = 0;
        u64 top = 0;
        bool fell = false;
        for (size_t i = 0; i < s.size(); ++i) {
            if (i && s[i].count > s[i - 1].count) ++rises, last_rise = i;
            if (s[i].count > top) top = s[i].count;
            else if (s[i].count * 10 < top * 9) fell = true;
        }
        g.growth.grows = rises >= 3 && !fell && last_rise * 3 >= (s.size() - 1) * 2 && g.growth.count * 5 >= static_cast<i64>(s.back().count);
        // Its bytes in a few characters, from none to the most it had.
        constexpr size_t kCells = 12;
        constexpr const char* kBars[] = {"\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87", "\xE2\x96\x88"};
        g.trend.clear();
        u64 most = 1;
        for (const Sample& x : s) most = std::max(most, x.bytes);
        if (s.size() > 1)
            for (size_t c = 0; c < kCells; ++c) {
                const u64 at = s.front().ms + (s.back().ms - s.front().ms) * c / (kCells - 1);
                const auto after = std::ranges::upper_bound(s, at, {}, &Sample::ms);
                const u64 b = after == s.begin() ? s.front().bytes : std::prev(after)->bytes;
                g.trend += kBars[std::min<u64>(b * 7 / most + (b * 7 % most ? 1 : 0), 7)];
            }
    }
    if (turn_ == 1) first_ = v->now;
    std::erase_if(groups_, [&](const auto& g) { return g.second.turn != turn_; });
}

void HeapTrend::renamed(const HeapView& was, const HeapView& now) {
    for (size_t i = 0; i < std::min(was.blocks.size(), now.blocks.size()); ++i) {
        const u32 a = was.blocks[i].group, b = now.blocks[i].group;
        if (a >= was.groups.size() || b >= now.groups.size() || was.groups[a].key == now.groups[b].key || groups_.contains(now.groups[b].key)) continue;
        if (auto old = groups_.extract(was.groups[a].key)) {
            old.key() = now.groups[b].key;
            groups_.insert(std::move(old));
        }
    }
}

std::vector<u32> heap_order(const HeapView& v) {
    std::vector<u32> out;
    for (u32 i = 0; i < v.groups.size(); ++i)
        if (v.groups[i].count) out.push_back(i);
    std::ranges::stable_sort(out, [&](u32 a, u32 b) {
        const HeapGroup &x = v.groups[a], &y = v.groups[b];
        if (x.growth.grows != y.growth.grows) return x.growth.grows;
        if (x.growth.grows && x.growth.bytes != y.growth.bytes) return x.growth.bytes > y.growth.bytes;
        return x.bytes != y.bytes ? x.bytes > y.bytes : x.key < y.key;
    });
    return out;
}

// ---------------------------------------------------------------- in words

std::string heap_bytes(u64 n) {
    char b[32];
    if (n < 1024) std::snprintf(b, sizeof b, "%u B", static_cast<unsigned>(n));
    else if (n < 1024 * 1024) std::snprintf(b, sizeof b, "%.1f KB", static_cast<double>(n) / 1024);
    else if (n < 1ull << 30) std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(n) / 1048576);
    else std::snprintf(b, sizeof b, "%.1f GB", static_cast<double>(n) / 1073741824);
    return b;
}

std::string heap_time(u64 t, u32 per_ms) {
    char b[48];
    const u64 ms = t / std::max<u32>(1, per_ms);
    if (per_ms > 1 && ms < 10) return std::snprintf(b, sizeof b, "%.2f ms", static_cast<double>(t) / per_ms), b;
    if (ms < 1000) std::snprintf(b, sizeof b, "%u ms", static_cast<unsigned>(ms));
    else if (ms < 60'000) std::snprintf(b, sizeof b, "%.1f s", static_cast<double>(ms) / 1000);
    else if (ms < 3'600'000) std::snprintf(b, sizeof b, "%u min %u s", static_cast<unsigned>(ms / 60'000), static_cast<unsigned>(ms / 1000 % 60));
    else std::snprintf(b, sizeof b, "%u h %u min", static_cast<unsigned>(ms / 3'600'000), static_cast<unsigned>(ms / 60'000 % 60));
    return b;
}

std::string heap_arena_words(const HeapArena& a) {
    std::string s = a.name;
    if (a.apart) return s + kDot + counted(a.count, "block", "blocks") + ", " + heap_bytes(a.used);
    s += kDot + hex_of(a.lo) + kDot + heap_bytes(a.hi - a.lo) + kDot;
    const u64 all = a.used + a.free;
    s += std::to_string(all ? static_cast<int>(std::lround(100 * static_cast<double>(a.used) / static_cast<double>(all))) : 0) + "% used";
    if (!a.free) return s + kDot + "no hole";
    s += kDot + heap_bytes(a.free) + " free in " + counted(a.holes, "hole", "holes");
    if (a.holes > 1) s += ", the largest " + heap_bytes(a.largest);
    return s;
}

std::vector<std::string> heap_lines(const HeapView& v) {
    std::vector<std::string> out;
    out.push_back(v.title + kDot + v.allocator + (v.ended ? std::string(kDot) + "ended: what it held then" : std::string()));
    std::string held = heap_bytes(v.bytes) + " held in " + counted(v.blocks.size(), "block", "blocks") + kDot + heap_bytes(v.most) + " at most";
    if (v.made >= 0) held += kDot + counted(static_cast<u64>(v.made), "allocation", "allocations") + (v.freed >= 0 ? ", " + counted(static_cast<u64>(v.freed), "free", "frees") : "");
    if (v.least_free >= 0) held += std::string(kDot) + "least ever free " + heap_bytes(static_cast<u64>(v.least_free));
    out.push_back(std::move(held));
    // The arena whose free room is the most broken up, by how much of it that is.
    const HeapArena* worst = nullptr;
    u64 free = 0;
    const auto lost = [](const HeapArena& a) { return a.free - a.largest; };
    for (const HeapArena& a : v.arenas) {
        free += a.free;
        if (!worst || lost(a) > lost(*worst)) worst = &a;
    }
    if (!worst || !free) {
        out.push_back("No free room between the blocks");
    } else if (!lost(*worst)) {
        out.push_back("Free room: " + heap_bytes(free) + ", none of it broken up");
    } else {
        const int part = static_cast<int>(std::lround(100 * worst->broken()));
        const bool bad = part >= 50 && worst->holes >= 8 && worst->free >= (worst->hi - worst->lo) / 10;
        out.push_back(std::string(bad ? "Fragmented: " : "Free room: ") + heap_bytes(worst->free) + " free" + (v.arenas.size() > 1 ? " in " + worst->name : "") +
                      " is in " + counted(worst->holes, "hole", "holes") + ", the largest " + heap_bytes(worst->largest) + (part ? " (" + std::to_string(part) + "% of it elsewhere)" : ""));
    }
    return out;
}

std::string heap_growth_words(const HeapView& v) {
    std::string out;
    size_t more = 0;
    for (const u32 i : heap_order(v)) {
        const HeapGroup& g = v.groups[i];
        if (!g.growth.grows) break;
        if (!out.empty()) {
            ++more;
            continue;
        }
        out = "Keeps growing: " + g.place.name;
        if (!g.place.file.empty()) out += " (" + g.place.file.substr(g.place.file.find_last_of('/') + 1) + ":" + std::to_string(g.place.line) + ")";
        out += ", +" + heap_bytes(static_cast<u64>(std::max<i64>(g.growth.bytes, 0))) + " in " + counted(static_cast<u64>(std::max<i64>(g.growth.count, 0)), "block", "blocks") + " over " + heap_time(g.growth.ms, v.per_ms);
    }
    return more ? out + ", and " + std::to_string(more) + " more" : out;
}

std::string heap_columns(const HeapView& v) {
    return "  " + right("held", 9) + right("blocks", 9) + (v.made >= 0 && !v.groups.empty() && v.groups.front().made >= 0 ? right("made", 10) + right("freed", 10) : "") + right("since", 11) + "  over time     held by";
}

std::string heap_group_words(const HeapView& v, const HeapGroup& g) {
    std::string s = "  " + right(heap_bytes(g.bytes), 9) + right(std::to_string(g.count), 9);
    if (v.made >= 0 && g.made >= 0) s += right(std::to_string(g.made), 10) + right(std::to_string(std::max<i64>(g.freed, 0)), 10);
    const i64 d = g.growth.bytes;
    s += right(d ? (d > 0 ? "+" : "-") + heap_bytes(static_cast<u64>(d > 0 ? d : -d)) : "", 11);
    s += "  " + (g.trend.empty() ? std::string(12, ' ') : g.trend) + "  ";
    if (g.growth.grows) s += "grows: ";
    s += g.place.name;
    if (!g.place.file.empty()) s += "  " + g.place.file.substr(g.place.file.find_last_of('/') + 1) + (g.place.line ? ":" + std::to_string(g.place.line) : "");
    return s;
}

std::string heap_spot_words(const HeapView& v, const HeapSpot& s) {
    if (!s.block) return hex_of(s.lo) + kDot + "a hole of " + heap_bytes(s.hi - s.lo);
    const HeapBlock& b = *s.block;
    std::string out = hex_of(s.data) + kDot + (b.asked ? heap_bytes(b.asked) + (b.size > b.asked ? " (takes " + heap_bytes(b.size) + ")" : "") : heap_bytes(b.size));
    if (v.now >= b.born) out += kDot + ("held for " + heap_time(v.now - b.born, v.per_ms));
    if (b.group < v.groups.size()) {
        const HeapPlace& p = v.groups[b.group].place;
        out += kDot + p.name;
        if (!p.file.empty()) out += " (" + p.file.substr(p.file.find_last_of('/') + 1) + (p.line ? ":" + std::to_string(p.line) : "") + ")";
    }
    return out;
}

}  // namespace blit

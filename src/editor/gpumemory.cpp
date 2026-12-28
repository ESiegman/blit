#include "gpumemory.hpp"
#include "mdtext.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";
constexpr size_t kPoints = 1500;    // of a plot's line
constexpr size_t kHoleTimes = 160;  // the times its holes are measured at
constexpr size_t kGrowTimes = 64;   // and what each caller holds
constexpr size_t kListed = 50;      // rows of a table

std::string counted(u64 n, const char* one, const char* many) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s + " " + (n == 1 ? one : many);
}
std::string hex_of(u64 a) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(a));
    return b;
}
// The addresses a pool ever had, and what of them is held now.
class Ground {
public:
    explicit Ground(u32 gap) : gap_(gap) {}
    void take(const GpuUse::Event& e, u32 event) {
        if (e.free) {
            live_.erase(e.address);
            return;
        }
        live_[e.address] = {e.bytes, event};
        // (Joined to those it touches, or all but.)
        u64 lo = e.address, hi = e.address + e.bytes;
        auto it = had_.upper_bound(hi + gap_);
        while (it != had_.begin()) {
            const auto before = std::prev(it);
            if (before->second + gap_ < lo) break;
            lo = std::min(lo, before->first), hi = std::max(hi, before->second);
            it = had_.erase(before);
        }
        had_[lo] = hi;
    }
    struct Block {
        u64 bytes = 0;
        u32 event = 0;
    };
    const std::map<u64, Block>& live() const { return live_; }
    // Each stretch with two blocks or more in it: from its first block to the end of its last.
    template <typename Fn>
    void stretches(Fn&& fn) const {
        auto it = live_.begin();
        for (const auto& [lo, hi] : had_) {
            while (it != live_.end() && it->first < lo) ++it;
            const auto first = it;
            size_t n = 0;
            u64 end = lo;
            for (; it != live_.end() && it->first < hi; ++it) ++n, end = std::max(end, it->first + it->second.bytes);
            if (n > 1) fn(first, it, end);
        }
    }
    GpuHoles holes(u64 t) const {
        GpuHoles h;
        h.t = t;
        for (const auto& [at, b] : live_) h.held += b.bytes;
        stretches([&](auto from, auto to, u64) {
            u64 end = from->first + from->second.bytes;
            for (auto it = std::next(from); it != to; ++it) {
                if (it->first > end + gap_) h.free += it->first - end, h.largest = std::max(h.largest, it->first - end), ++h.count;
                end = std::max(end, it->first + it->second.bytes);
            }
        });
        return h;
    }

private:
    u32 gap_;
    std::map<u64, Block> live_;
    std::map<u64, u64> had_;  // (where each stretch starts: where it ends)
};

// So many points at most, none of the peaks lost: of each part of the time, its least, its most and its last.
std::vector<std::pair<u64, u64>> thinned(const std::vector<std::pair<u64, u64>>& all) {
    if (all.size() <= kPoints) return all;
    std::vector<std::pair<u64, u64>> out;
    const size_t parts = kPoints / 3;
    for (size_t p = 0; p < parts; ++p) {
        const size_t from = all.size() * p / parts, to = all.size() * (p + 1) / parts;
        size_t keep[3] = {from, from, to - 1};
        for (size_t i = from; i < to; ++i) {
            if (all[i].second < all[keep[0]].second) keep[0] = i;
            if (all[i].second > all[keep[1]].second) keep[1] = i;
        }
        std::ranges::sort(keep);
        for (size_t k = 0; k < 3; ++k)
            if (!k || keep[k] != keep[k - 1]) out.push_back(all[keep[k]]);
    }
    return out;
}

u64 since(const TraceIndex& ix, u64 t) { return t > ix.start() ? t - ix.start() : 0; }

}  // namespace

GpuMemory gpu_memory(const TraceIndex& ix, const GpuUse& use) {
    GpuMemory m;
    m.pools.resize(use.pools.size());
    m.group.resize(use.events.size());
    const GpuPlaces places(ix, use);
    std::vector<std::map<std::string, u32>> keys(use.pools.size());
    std::vector<std::vector<u32>> of(use.pools.size());  // (each pool's events)
    std::vector<bool> pages(use.pools.size(), true);
    for (u32 i = 0; i < use.events.size(); ++i) {
        const GpuUse::Event& e = use.events[i];
        GpuPoolStory& p = m.pools[e.pool];
        of[e.pool].push_back(i);
        if (e.address % 4096) pages[e.pool] = false;
        if (e.free) {
            ++p.frees;
            if (e.pair >= 0) m.group[i] = m.group[static_cast<size_t>(e.pair)];
            continue;
        }
        ++p.allocations;
        const GpuPlace at = places.of(e.corr, e.track, since(ix, e.t));
        std::string call = at.call.empty() ? std::string("a call the trace does not name") : gpu_same_name(at.call);
        if (e.name) call += " of " + ix.name_of(e.name);
        if (!at.in.empty()) call += " in " + gpu_same_name(at.in);
        // (A call known by its name alone stands for many places in the program: those of one size are one.)
        const std::string caller = call;
        if (at.file.empty() && at.in.empty() && !e.name) call += ", " + gpu_bytes(e.bytes) + " each";
        const std::string key = call + "\n" + at.file + ":" + std::to_string(at.line);
        const auto [it, first] = keys[e.pool].try_emplace(key, static_cast<u32>(p.groups.size()));
        if (first) {
            HeapGroup g;
            g.key = key, g.place = {call, at.file, at.line}, g.made = g.freed = 0;
            p.groups.push_back(std::move(g));
            p.callers.push_back(caller);
        }
        m.group[i] = it->second;
    }
    for (u32 k = 0; k < use.pools.size(); ++k) {
        GpuPoolStory& p = m.pools[k];
        // (A driver hands out whole pages, and rounds up to them; an allocator of the program's cuts finer.)
        p.gap = pages[k] ? 64 * 1024 : 512;
        Ground ground(p.gap);
        // What each caller holds from each look on, whatever comes: the least
        // it holds later. What each step allocates and frees hides no leak so,
        // and a step the trace ends in the middle of is none.
        struct Held {
            u64 blocks = 0, bytes = 0;
        };
        std::vector<Held> now(p.groups.size());
        std::vector<std::vector<Held>> looks(1, now);  // (the least since the one before)
        std::vector<std::pair<u64, u64>> all;
        u64 held = 0;
        const std::vector<u32>& mine = of[k];
        const u64 end = ix.length();
        // The times what is held is looked at: evenly over the events, each once what happened by then is taken in.
        const size_t hole_step = std::max<size_t>(1, mine.size() / kHoleTimes);
        for (size_t i = 0; i < mine.size(); ++i) {
            const GpuUse::Event& e = use.events[mine[i]];
            const u64 t = since(ix, e.t);
            while (looks.size() <= kGrowTimes && t > end / kGrowTimes * looks.size()) looks.push_back(now);
            const u32 by = m.group[mine[i]];
            Held& h = now[by];
            if (e.free) held -= std::min(held, e.bytes), h.bytes -= std::min(h.bytes, e.bytes), h.blocks -= h.blocks ? 1 : 0, ++p.groups[by].freed;
            else held += e.bytes, h.bytes += e.bytes, ++h.blocks, ++p.groups[by].made;
            Held& least = looks.back()[by];
            least = {std::min(least.blocks, h.blocks), std::min(least.bytes, h.bytes)};
            if (held > p.peak) p.peak = held, p.peak_t = t;
            if (!all.empty() && all.back().first == t) all.back().second = held;
            else all.emplace_back(t, held);
            if (!use.pools[k].addressed) continue;
            ground.take(e, mine[i]);
            if (i % hole_step && i + 1 != mine.size()) continue;
            p.holes.push_back(ground.holes(t));
            const GpuHoles& last = p.holes.back();
            if (last.free - last.largest > p.worst.free - p.worst.largest || (last.free - last.largest == p.worst.free - p.worst.largest && last.free > p.worst.free)) p.worst = last;
        }
        while (looks.size() <= kGrowTimes + 1) looks.push_back(now);
        for (size_t i = looks.size() - 1; i-- > 0;)
            for (size_t g = 0; g < now.size(); ++g) looks[i][g] = {std::min(looks[i][g].blocks, looks[i + 1][g].blocks), std::min(looks[i][g].bytes, looks[i + 1][g].bytes)};
        HeapTrend trend;
        HeapView v;
        v.groups = std::move(p.groups);
        for (size_t i = 0; i < looks.size(); ++i) {
            for (size_t g = 0; g < now.size(); ++g) v.groups[g].count = looks[i][g].blocks, v.groups[g].bytes = looks[i][g].bytes;
            v.now = end / kGrowTimes * i / 1000;
            trend.take(&v, false);
        }
        // (And by the middle of the trace a fair part of it was there: what comes all at once is not growth.)
        for (size_t g = 0; g < now.size(); ++g) v.groups[g].growth.grows &= looks[looks.size() / 2][g].blocks * 5 >= now[g].blocks;
        p.left = held, p.blocks_left = ground.live().size();
        p.in_use = thinned(all);
        p.groups = std::move(v.groups);
    }
    return m;
}

HeapView gpu_heap_at(const TraceIndex& ix, const GpuUse& use, const GpuMemory& m, u32 pool, u64 t) {
    HeapView v;
    v.per_ms = 1000;
    if (pool >= use.pools.size()) return v;
    const GpuUse::Pool& of = use.pools[pool];
    const GpuPoolStory& p = m.pools[pool];
    v.title = of.words() + (use.pools.size() > 1 ? " of " + of.process : std::string()) + " at " + gpu_time(t);
    v.allocator = "from the trace";
    v.now = t / 1000, v.made = v.freed = 0;
    v.groups = p.groups;
    for (HeapGroup& g : v.groups) g.made = g.freed = 0;
    if (!of.addressed) v.note = "The trace does not say where each block is: there is no map of it";
    Ground ground(p.gap);
    u64 held = 0;
    for (size_t i = 0; i < use.events.size() && since(ix, use.events[i].t) <= t; ++i) {
        const GpuUse::Event& e = use.events[i];
        if (e.pool != pool) continue;
        HeapGroup& g = v.groups[m.group[i]];
        if (e.free) ++v.freed, ++g.freed, held -= std::min(held, e.bytes);
        else ++v.made, ++g.made, held += e.bytes;
        v.most = std::max(v.most, held);
        if (of.addressed) ground.take(e, static_cast<u32>(i));
    }
    for (const auto& [at, b] : ground.live()) v.blocks.push_back({.at = at, .size = b.bytes, .asked = b.bytes, .group = m.group[b.event], .born = since(ix, use.events[b.event].t) / 1000});
    ground.stretches([&](auto from, auto, u64 end) { v.arenas.push_back({.name = "Memory " + std::to_string(v.arenas.size() + 1), .lo = from->first, .hi = end, .gap = p.gap}); });
    heap_arrange(&v);
    return v;
}

DiagramPage gpu_memory_page(const TraceIndex& ix, const GpuUse& use, const GpuMemory& m, const std::string& name) {
    DiagramPage page;
    page.title = "GPU memory: " + name;
    const double unit = ix.length() >= 10'000'000'000 ? 1e9 : ix.length() >= 1'000'000 ? 1e6 : 1e3;
    const std::string axis = std::string("time (") + (unit == 1e9 ? "s" : unit == 1e6 ? "ms" : "\xC2\xB5s") + ")";
    const auto x = [&](u64 t) { return static_cast<double>(t) / unit; };
    const auto mib = [](u64 b) { return static_cast<double>(b) / 1048576.0; };
    // The pools that take the most first.
    std::vector<u32> order;
    for (u32 k = 0; k < m.pools.size(); ++k)
        if (m.pools[k].allocations || m.pools[k].frees) order.push_back(k);
    std::ranges::stable_sort(order, [&](u32 a, u32 b) { return m.pools[a].peak > m.pools[b].peak; });
    bool several = false, unplaced = false;
    for (const u32 k : order) several |= use.pools[k].process != use.pools[order[0]].process, unplaced |= !use.pools[k].addressed;

    std::string table = "| Memory | Most in use | When | At the end | Allocations | Frees |\n|---|---|---|---|---|---|\n", rest;
    u64 left = 0;
    for (const u32 k : order) {
        const GpuUse::Pool& of = use.pools[k];
        const GpuPoolStory& p = m.pools[k];
        const std::string title = of.words() + (several ? kDot + of.process : std::string());
        left += p.left;
        // ---- the plots
        auto plots = std::make_shared<std::vector<DiagramPlot>>();
        DiagramPlot held{.title = "Memory in use", .x = axis, .y = "MiB", .lines = {{.name = "in use", .x = {}, .y = {}, .step = true}}, .rules = {{.at = x(p.peak_t), .name = "most: " + gpu_bytes(p.peak), .upright = true}}};
        for (const auto& [t, b] : p.in_use) held.lines[0].x.push_back(x(t)), held.lines[0].y.push_back(mib(b));
        held.lines[0].x.push_back(x(ix.length())), held.lines[0].y.push_back(mib(p.left));
        plots->push_back(std::move(held));
        if (p.worst.free) {
            DiagramPlot holes{.title = "Freed between blocks still held", .x = axis, .y = "MiB", .lines = {{.name = "all the holes", .x = {}, .y = {}, .step = true}, {.name = "the largest one", .x = {}, .y = {}, .step = true}}, .rules = {}};
            for (const GpuHoles& h : p.holes)
                for (const size_t i : {0u, 1u}) holes.lines[i].x.push_back(x(h.t)), holes.lines[i].y.push_back(mib(i ? h.largest : h.free));
            plots->push_back(std::move(holes));
        }
        // ---- in a line
        std::vector<u32> growing;
        for (u32 g = 0; g < p.groups.size(); ++g)
            if (p.groups[g].growth.grows) growing.push_back(g);
        std::ranges::stable_sort(growing, [&](u32 a, u32 b) { return p.groups[a].growth.bytes > p.groups[b].growth.bytes; });
        std::string about = gpu_bytes(p.peak) + " at most, at " + gpu_time(p.peak_t) + kDot + (p.left ? gpu_bytes(p.left) + " never freed" : std::string("all of it freed"));
        if (p.worst.free) about += kDot + gpu_bytes(p.worst.free) + " in " + counted(p.worst.count, "hole", "holes") + " at worst";
        if (!growing.empty()) about += kDot + std::string("keeps growing: ") + p.groups[growing[0]].place.name;
        page.diagrams.push_back({.name = title, .source = "", .why = "", .about = about, .plots = std::move(plots)});
        // ---- the details
        table += "| " + title + " | " + gpu_bytes(p.peak) + " | " + gpu_time(p.peak_t) + " | " + gpu_bytes(p.left) + " | " + std::to_string(p.allocations) + " | " + std::to_string(p.frees) + " |\n";
        rest += "\n## " + title + "\n\n";
        if (p.worst.free) {
            rest += gpu_lines("The most in holes, at " + gpu_time(p.worst.t) + ": " + gpu_bytes(p.worst.free) + " in " + counted(p.worst.count, "hole", "holes") + ", the largest " + gpu_bytes(p.worst.largest) + ", with " + gpu_bytes(p.worst.held) + " in use.") + "\n\n";
        } else if (of.addressed) {
            rest += "Nothing was freed between blocks still held: no holes.\n\n";
        }
        if (!growing.empty()) {
            rest += "Keeps growing to the trace's end (a leak does, and so does a cache still filling):\n\n| Allocated by | Held at the end | Blocks | Over time |\n|---|---|---|---|\n";
            for (size_t i = 0; i < std::min(growing.size(), kListed); ++i) {
                const HeapGroup& g = p.groups[growing[i]];
                rest += "| " + md_code_cell(g.place.name) + (g.place.file.empty() ? "" : " (" + g.place.file.substr(g.place.file.find_last_of('/') + 1) + ":" + std::to_string(g.place.line) + ")") + " | " + gpu_bytes(g.bytes) + " | " + std::to_string(g.count) + " | " + g.trend + " |\n";
            }
            rest += "\n";
        }
        if (!p.left) {
            rest += "Everything allocated was freed.\n";
            continue;
        }
        if (!of.addressed) {
            rest += gpu_bytes(p.left) + " was never freed. The trace does not say where each block is, so not which.\n";
            continue;
        }
        std::vector<u32> kept;
        for (u32 i = 0; i < use.events.size(); ++i)
            if (use.events[i].pool == k && !use.events[i].free && use.events[i].pair < 0) kept.push_back(i);
        std::ranges::stable_sort(kept, [&](u32 a, u32 b) { return use.events[a].bytes > use.events[b].bytes; });
        rest += "Never freed (" + std::to_string(kept.size()) + ", largest first):\n\n| Address | Size | Allocated by | At |\n|---|---|---|---|\n";
        for (size_t i = 0; i < std::min(kept.size(), kListed); ++i) {
            const GpuUse::Event& e = use.events[kept[i]];
            const HeapPlace& by = p.groups[m.group[kept[i]]].place;
            rest += "| `" + hex_of(e.address) + "` | " + gpu_bytes(e.bytes) + " | " + md_code_cell(p.callers[m.group[kept[i]]]) +
                    (by.file.empty() ? "" : " (" + by.file.substr(by.file.find_last_of('/') + 1) + ":" + std::to_string(by.line) + ")") + " | " + gpu_time(since(ix, e.t)) + " |\n";
        }
        if (kept.size() > kListed) rest += "\n(and " + std::to_string(kept.size() - kListed) + " more)\n";
    }
    if (page.diagrams.size() == 1) page.heading = page.diagrams[0].name;
    else page.heading = left ? gpu_bytes(left) + " never freed" : std::string("Everything allocated was freed");
    page.details = "# GPU memory\n\n" + table;
    if (use.unknown_frees) page.details += "\n" + gpu_lines(counted(use.unknown_frees, "free", "frees") + " of memory allocated before the trace began " + (use.unknown_frees == 1 ? "is" : "are") + " not counted.") + "\n";
    if (!use.failed.empty()) {
        const GpuPlaces places(ix, use);
        page.details += "\nAllocations that failed (" + std::to_string(use.failed.size()) + "):\n\n| Memory | Size | Asked by | At |\n|---|---|---|---|\n";
        for (size_t i = 0; i < std::min(use.failed.size(), kListed); ++i) {
            const GpuUse::Event& e = use.failed[i];
            const std::string call = places.of(e.corr, e.track, since(ix, e.t)).call;
            page.details += "| " + use.pools[e.pool].words() + " | " + gpu_bytes(e.bytes) + " | " + md_code_cell(call.empty() ? std::string("a call the trace does not name") : call) + " | " + gpu_time(since(ix, e.t)) + " |\n";
        }
        if (use.failed.size() > kListed) page.details += "\n(and " + std::to_string(use.failed.size() - kListed) + " more)\n";
    }
    page.details += rest;
    page.details += "\n" + gpu_lines("A hole is memory freed between two blocks still held. An allocator that keeps its memory (PyTorch's, a pool of your own) can fill it only with something smaller; one that is given back to the driver each time is not lost.") + "\n";
    if (unplaced) page.details += "\n" + gpu_lines("Where the trace does not say each block's address, neither holes nor which blocks were kept can be told: a newer Nsight Systems records them.") + "\n";
    return page;
}

}  // namespace blit

#include "gpucopies.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <tuple>

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";

struct Stretch {
    u64 t0 = 0, t1 = 0;
};

// Stretches of time in order, none touching: how much of them lies in [a, b).
class Busy {
public:
    void take(std::vector<Stretch> all) {
        std::ranges::sort(all, {}, &Stretch::t0);
        for (const Stretch& s : all) {
            if (!at_.empty() && s.t0 <= at_.back().t1) at_.back().t1 = std::max(at_.back().t1, s.t1);
            else if (s.t1 > s.t0) at_.push_back(s);
        }
        sum_.assign(1, 0);
        for (const Stretch& s : at_) sum_.push_back(sum_.back() + s.t1 - s.t0);
    }
    u64 before(u64 t) const {
        const size_t n = starts_before(t);
        return n ? sum_[n - 1] + std::min(t, at_[n - 1].t1) - at_[n - 1].t0 : 0;
    }
    u64 in(u64 a, u64 b) const { return b > a ? before(b) - before(a) : 0; }
    size_t starts_before(u64 t) const { return static_cast<size_t>(std::ranges::partition_point(at_, [&](const Stretch& s) { return s.t0 < t; }) - at_.begin()); }
    u64 all() const { return sum_.back(); }
    const std::vector<Stretch>& at() const { return at_; }

private:
    std::vector<Stretch> at_;
    std::vector<u64> sum_{0};
};

struct Kernel {
    u64 t0 = 0, t1 = 0;
    u32 span = 0;
    i64 queue = -1;
};

const char* way_words(GpuUse::Way w) { return w == GpuUse::Way::kIn ? "Host to GPU" : "GPU to host"; }

std::string counted(u64 n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string cell(std::string s) {
    if (s.empty()) return "";
    std::erase(s, '`');
    for (size_t i = 0; (i = s.find('|', i)) != std::string::npos; i += 2) s.replace(i, 1, "\\|");
    return "`" + s + "`";
}

// The devices' names, without the process where there is only the one.
std::vector<std::string> names_of(const GpuUse& use) {
    std::vector<std::string> out = use.devices;
    const auto process = [](const std::string& s) { return s.substr(0, s.rfind(", ") == std::string::npos ? 0 : s.rfind(", ") + 2); };
    if (!out.empty() && std::ranges::all_of(out, [&](const std::string& s) { return process(s) == process(use.devices[0]); }))
        for (std::string& s : out) s.erase(0, process(s).size());
    return out;
}

}  // namespace

const char* copy_why(CopyWhy w) {
    switch (w) {
        case CopyWhy::kWaits: return "the call waits for it";
        case CopyWhy::kPageable: return "the host's memory is not pinned";
        case CopyWhy::kStream: return "the kernels are behind it in its stream";
        case CopyWhy::kQueued: return "the kernels were launched, and waited for it";
        case CopyWhy::kLate: return "nothing was launched until it was over";
        case CopyWhy::kNoCall: return "the trace has no call for it";
    }
    return "";
}

const char* copy_cure(CopyWhy w) {
    switch (w) {
        case CopyWhy::kWaits: return "The program can do nothing until such a call returns. Use its asynchronous form (cudaMemcpyAsync, hipMemcpyAsync; non_blocking=True in PyTorch) from pinned memory, in a stream of its own.";
        case CopyWhy::kPageable: return "The driver first copies memory that is not pinned into its own, piece by piece, and even an asynchronous call waits for that. Allocate it pinned (cudaHostAlloc, hipHostMalloc; pin_memory=True in PyTorch).";
        case CopyWhy::kStream: return "A stream runs what is put in it in order. Give copies a stream of their own, and have the kernels that need the data wait for an event recorded after it.";
        case CopyWhy::kQueued: return "The kernels that follow were already there: if it is not they that need this data, let only the one that does wait for it (an event), and start the copy before the kernels ahead of it.";
        case CopyWhy::kLate: return "The GPU had no other work while it ran. Ask for the next step's copy before launching this step's kernels, into a second buffer.";
        case CopyWhy::kNoCall: return "Record the program's API calls too (rocprofv3 --hip-trace, nsys --trace=cuda) to see why.";
    }
    return "";
}

CopyReport gpu_copies(const TraceIndex& ix, const GpuUse& use) {
    CopyReport r;
    r.devices.resize(use.devices.size());
    const std::vector<TraceSpan>& spans = ix.spans();
    // Each device's kernels, by their start.
    std::vector<std::vector<Kernel>> kernels(use.devices.size());
    std::map<u32, const GpuUse::Queue*> queues;
    std::map<u32, i64> copy_tracks;  // (a track of copies: where its spans begin among all, by track then start)
    for (const GpuUse::Queue& q : use.queues) queues[q.track] = &q;
    for (const GpuUse::Copy& c : use.copies) copy_tracks[c.track] = -1;
    for (u32 i = 0; i < spans.size(); ++i) {
        const TraceSpan& s = spans[i];
        if (const auto q = queues.find(s.track); q != queues.end() && (!q->second->cat || q->second->cat == s.cat)) kernels[q->second->device].push_back({s.t0, s.t1, i, q->second->queue});
        if (const auto c = copy_tracks.find(s.track); c != copy_tracks.end() && c->second < 0) c->second = i;
    }
    const GpuPlaces places(ix, use);
    const auto span_of = [&](u32 track, u64 t0, u64 t1) -> i64 {
        const i64 first = copy_tracks.at(track);
        if (first < 0) return -1;
        const auto of_track = std::ranges::subrange(spans.begin() + first, spans.end());
        auto it = std::ranges::partition_point(of_track, [&](const TraceSpan& s) { return s.track == track && s.t0 < t0; });
        for (; it != spans.end() && it->track == track && it->t0 == t0; ++it)
            if (it->t1 == t1) return it - spans.begin();
        return -1;
    };
    // When a kernel was launched: its call's start, or ~0 where that is not known.
    const auto launched = [&](const Kernel& k) {
        u64 t = ~0ull;
        for (const u32 s : ix.flow(k.span))
            if (ix.tracks()[spans[s].track].kind == TraceKind::kThread && !queues.contains(spans[s].track)) t = std::min(t, spans[s].t0);
        return t;
    };

    using Key = std::tuple<u32, u8, u8, std::string>;
    std::map<Key, CopyGroup> groups;
    for (u32 d = 0; d < use.devices.size(); ++d) {
        CopyDevice& on = r.devices[d];
        std::ranges::sort(kernels[d], {}, &Kernel::t0);
        Busy busy;
        std::vector<Stretch> all;
        for (const Kernel& k : kernels[d]) all.push_back({k.t0, k.t1});
        busy.take(std::move(all));
        std::vector<GpuUse::Copy> copies;
        for (GpuUse::Copy c : use.copies)
            if (c.device == d) c.t0 -= std::min(c.t0, ix.start()), c.t1 -= std::min(c.t1, ix.start()), copies.push_back(c);
        std::ranges::stable_sort(copies, {}, &GpuUse::Copy::t0);
        on.kernels = busy.all(), on.copies = copies.size();
        u64 first = ~0ull, last = 0;
        if (!busy.at().empty()) first = busy.at().front().t0, last = busy.at().back().t1;
        for (const GpuUse::Copy& c : copies) {
            on.bytes += c.bytes, on.time += c.t1 - c.t0, on.beside += busy.in(c.t0, c.t1);
            first = std::min(first, c.t0), last = std::max(last, c.t1);
        }
        on.span = last > first ? last - first : 0;

        for (const GpuUse::Way way : {GpuUse::Way::kIn, GpuUse::Way::kOut}) {
            // The copies of one direction, in a row as long as no kernel starts between two.
            struct Row {
                std::vector<const GpuUse::Copy*> of;
                u64 t0 = 0, t1 = 0, alone = 0;
                u64 last = 0, taken = 0;  // where its last copy starts; the kernel time its copies already ran beside
            };
            std::vector<Row> rows;
            size_t where = 0;
            for (const GpuUse::Copy& c : copies) {
                if (c.way != way) continue;
                const size_t at = busy.starts_before(c.t0);
                if (rows.empty() || at != where) rows.push_back({{}, c.t0, c.t0});
                Row& w = rows.back();
                where = at;
                // (Two at once take their time together only once.)
                const u64 from = std::max(c.t0, w.t1);
                w.last = c.t0;
                if (way == GpuUse::Way::kIn) w.taken = busy.in(w.t0, std::min(w.t1, c.t0));
                if (c.t1 > from) w.alone += c.t1 - from - busy.in(from, c.t1);
                if (way == GpuUse::Way::kOut) w.taken = busy.in(w.t0, c.t1);
                w.t1 = std::max(w.t1, c.t1);
                w.of.push_back(&c);
            }
            for (size_t i = 0; i < rows.size(); ++i) {
                const Row& w = rows[i];
                // The kernels it could have run beside: since the row before it, or until the one after.
                const u64 kernels_there = way == GpuUse::Way::kIn ? busy.in(i ? rows[i - 1].t1 : 0, w.last) : busy.in(w.t0, i + 1 < rows.size() ? rows[i + 1].t0 : ~0ull);
                const u64 work = kernels_there - std::min(kernels_there, w.taken), saved = std::min(w.alone, work);
                u64 own = 0;  // (the copies' times alone, each for itself: what is saved is shared out by them)
                for (const GpuUse::Copy* c : w.of) own += c->t1 - c->t0 - busy.in(c->t0, c->t1);
                on.saved += saved;
                for (const GpuUse::Copy* c : w.of) {
                    const u64 alone = c->t1 - c->t0 - busy.in(c->t0, c->t1);
                    if (!own || alone * 10 < c->t1 - c->t0) continue;  // (beside kernels all but a tenth of it)
                    if (!work) {
                        ++on.nothing;
                        continue;
                    }
                    const i64 call = places.call(c->corr);
                    CopyWhy why = CopyWhy::kNoCall;
                    if (c->pageable) {
                        why = CopyWhy::kPageable;
                    } else if (call >= 0 && spans[static_cast<size_t>(call)].t1 >= c->t1) {
                        why = CopyWhy::kWaits;
                    } else if (call >= 0 || c->queue >= 0) {
                        const auto next = std::ranges::lower_bound(kernels[d], c->t1, {}, &Kernel::t0);
                        why = CopyWhy::kLate;
                        if (next != kernels[d].end() && launched(*next) < c->t1) why = next->queue >= 0 && next->queue == c->queue ? CopyWhy::kStream : CopyWhy::kQueued;
                    }
                    const GpuPlace at = places.of(c->corr, -1, c->t0);
                    CopyGroup& g = groups[{d, static_cast<u8>(way), static_cast<u8>(why), gpu_same_name(at.call + "\n" + at.in) + "\n" + at.file + ":" + std::to_string(at.line)}];
                    const i64 span = span_of(c->track, c->t0, c->t1);
                    const auto lasts = [&](i64 s) { return s < 0 ? 0 : spans[static_cast<size_t>(s)].t1 - spans[static_cast<size_t>(s)].t0; };
                    if (g.longest < 0 || lasts(span) > lasts(g.longest)) g.longest = span, g.place = at;
                    g.device = d, g.way = way, g.why = why;
                    ++g.count, g.bytes += c->bytes, g.alone += alone;
                    g.saved += static_cast<u64>(std::llround(static_cast<double>(saved) * static_cast<double>(alone) / static_cast<double>(own)));
                }
            }
        }
    }
    for (auto& [key, g] : groups) r.groups.push_back(std::move(g));
    std::ranges::stable_sort(r.groups, [](const CopyGroup& a, const CopyGroup& b) { return a.saved > b.saved; });
    return r;
}

std::string copy_group_words(const GpuUse& use, const CopyGroup& g) {
    const std::vector<std::string> names = names_of(use);
    return std::string(way_words(g.way)) + (names.size() > 1 ? " (" + names[g.device] + ")" : std::string()) + ": " + (g.place.call.empty() ? std::string("a call not in the trace") : g.place.call) + ", " + counted(g.count, "copy", "copies") + ", up to " + gpu_time(g.saved);
}

std::string gpu_copies_page(const GpuUse& use, const CopyReport& r, const std::string& name) {
    std::string s = "# Copies that could overlap with work\n\n" + name + "\n\n";
    const std::vector<std::string> names = names_of(use);
    for (u32 d = 0; d < r.devices.size(); ++d) {
        const CopyDevice& on = r.devices[d];
        std::string line = "**" + names[d] + "**: ";
        if (!on.copies) {
            s += line + "no copies to or from the host.\n\n";
            continue;
        }
        line += counted(on.copies, "copy", "copies") + (on.bytes ? " of " + gpu_bytes(on.bytes) : std::string()) + " in " + gpu_time(on.time) + ", " + (on.beside ? gpu_time(on.beside) : std::string("none")) + " of it beside kernels. ";
        if (!on.kernels) line += "The trace has no kernels there to run beside.";
        else if (on.saved) line += "Overlapping the rest could save up to " + gpu_time(on.saved) + " of the " + gpu_time(on.span) + " its work took (" + std::to_string(on.span ? std::max<u64>(1, on.saved * 100 / on.span) : 0) + "%).";
        else line += "Nothing more to overlap.";
        if (on.nothing) line += " " + counted(on.nothing, "copy", "copies") + (on.nothing == 1 ? " has" : " have") + " no kernel to run beside: before the first one, or after the last.";
        s += gpu_lines(line) + "\n\n";
    }
    if (r.groups.empty()) return s;
    // Each reason, with what to do about it and the copies it holds for.
    std::vector<CopyWhy> whys;
    bool sized = false;
    for (const CopyGroup& g : r.groups) {
        if (std::ranges::find(whys, g.why) == whys.end()) whys.push_back(g.why);
        sized |= g.bytes > 0;
    }
    for (const CopyWhy w : whys) {
        std::string why = copy_why(w);
        why[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(why[0])));
        s += "## " + why + "\n\n" + gpu_lines(copy_cure(w)) + "\n\n";
        s += std::string("| Direction | Asked for by | Copies |") + (sized ? " Size |" : "") + " Alone | Could save |\n|---|---|---|" + (sized ? "---|" : "") + "---|---|\n";
        for (const CopyGroup& g : r.groups) {
            if (g.why != w) continue;
            s += std::string("| ") + way_words(g.way) + (names.size() > 1 ? kDot + names[g.device] : std::string()) + " | " + (g.place.call.empty() ? std::string("?") : cell(g.place.call)) +
                 (g.place.in.empty() ? std::string() : " in " + cell(gpu_same_name(g.place.in))) + (g.place.file.empty() ? "" : " (" + g.place.file.substr(g.place.file.find_last_of('/') + 1) + ":" + std::to_string(g.place.line) + ")") + " | " +
                 std::to_string(g.count) + " | " + (!sized ? std::string() : (g.bytes ? gpu_bytes(g.bytes) : std::string("?")) + " | ") + gpu_time(g.alone) + " | " + gpu_time(g.saved) + " |\n";
        }
        s += "\n";
    }
    s += gpu_lines("These are the most that could be saved: a copy to the GPU is held against the kernels before it, one from the GPU against those after it. Whether they use the same data, only the program knows; where they do, a second buffer lets one be filled while the other is worked on.") + "\n";
    return s;
}

}  // namespace blit

// A range of a trace as a profile: each span's own time in it (less what
// the spans under it took), under the spans that hold it, under its track.
// One pass over the range's spans, however many millions: the paths of
// calls are kept as a tree, and what a path took is added up over a 2048th
// of the range (more, of a great many paths) before the profile is told (where there are few spans, each
// is told by itself).
#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "profile.hpp"
#include "traceview.hpp"

namespace blit {

namespace {

constexpr u64 kEach = 100'000;  // (spans, up to which each is a sample of its own)
constexpr u64 kParts = 2048;
constexpr u64 kSamples = 200'000;  // (each time so many are told, the parts are twice as long from there: many paths, many millions of calls)

class RangeProfile {
public:
    RangeProfile(const TraceIndex& ix, u64 lo, u64 hi, Profile* out) : ix_(ix), lo_(lo), hi_(hi), out_(*out) {}

    bool run(const std::stop_token& stop) {
        const std::vector<TraceSpan>& spans = ix_.spans();
        u64 in = 0;
        std::vector<std::pair<u32, u32>> of(ix_.tracks().size());  // (each track's spans that start in the range)
        for (u32 tr = 0; tr < of.size(); ++tr) {
            const auto at = [&](u64 t) { return static_cast<u32>(std::ranges::partition_point(spans, [&](const TraceSpan& s) { return s.track < tr || (s.track == tr && s.t0 < t); }) - spans.begin()); };
            of[tr] = {at(lo_), at(hi_)};
            in += of[tr].second - of[tr].first;
        }
        part_ = in <= kEach ? 0 : std::max<u64>(1, (hi_ - lo_) / kParts);
        for (u32 tr = 0; tr < of.size(); ++tr) {
            const TraceTrack& track = ix_.tracks()[tr];
            if (track.kind == TraceKind::kGroup || track.kind == TraceKind::kCounter) continue;
            track_ = tr;
            open_.assign(track.rows, {});
            nodes_.assign(1, {});
            kids_.clear();
            for (u32 r = 0; r < track.rows; ++r)  // (those the range starts in)
                if (const i64 s = ix_.prev_span(tr, r, lo_); s >= 0 && spans[static_cast<size_t>(s)].t1 > lo_) visit(static_cast<u32>(s));
            for (u32 s = of[tr].first; s < of[tr].second; ++s) {
                if (s % 65536 == 0 && stop.stop_requested()) return false;
                visit(s);
            }
            for (Open& o : open_) close(&o);
            for (u32 n = 1; n < nodes_.size(); ++n) tell(n);
        }
        return true;
    }

private:
    struct Open {
        i64 span = -1;
        u32 node = 0;
        u64 own = 0;
    };
    struct Node {
        u32 parent = 0, name = 0;
        u64 part = 0, weight = 0, t = 0;  // (what is still to be told: of which part of the range, how long, from when)
    };

    u64 overlap(const TraceSpan& s) const {
        const u64 a = std::max(s.t0, lo_), b = std::min(s.t1, hi_);
        return b > a ? b - a : 0;
    }

    u32 kid(u32 parent, u32 name) {
        const auto [it, fresh] = kids_.try_emplace(static_cast<u64>(parent) << 32 | name, static_cast<u32>(nodes_.size()));
        if (fresh) nodes_.push_back({parent, name, 0, 0, 0});
        return it->second;
    }

    void visit(u32 si) {
        const TraceSpan& s = ix_.spans()[si];
        const auto holds = [&](const Open& o) { return o.span >= 0 && ix_.spans()[static_cast<size_t>(o.span)].t1 >= s.t1; };
        close(&open_[s.row]);
        u32 node = 0;
        if (s.row && ix_.tracks()[track_].nested && holds(open_[s.row - 1])) {
            node = open_[s.row - 1].node;
        } else {
            for (u32 up = 0; up < s.row; ++up)
                if (holds(open_[up])) node = kid(node, ix_.spans()[static_cast<size_t>(open_[up].span)].name);
        }
        const u64 mine = overlap(s);
        if (s.row)  // (it is not its caller's own)
            if (Open& o = open_[s.row - 1]; o.span >= 0)
                if (const TraceSpan& over = ix_.spans()[static_cast<size_t>(o.span)]; over.t0 <= s.t0 && over.t1 > s.t0) {
                    const u64 a = std::max(s.t0, lo_), b = std::min({s.t1, over.t1, hi_});  // (only what of it is within that one: tasks of a track may overlap)
                    if (b > a) o.own -= std::min(o.own, b - a);
                }
        open_[s.row] = {si, kid(node, s.name), mine};
    }

    void close(Open* o) {
        if (o->span >= 0 && o->own) {
            const u64 t = ix_.spans()[static_cast<size_t>(o->span)].t0;
            const u64 part = part_ ? std::max(t, lo_) / part_ : 0;
            Node& n = nodes_[o->node];
            if (n.weight && (!part_ || n.part != part)) tell(o->node);
            if (!n.weight) n.part = part, n.t = t;
            n.weight += o->own;
        }
        *o = {};
    }

    void tell(u32 node) {
        Node& n = nodes_[node];
        if (!n.weight) return;
        const std::string& track = ix_.tracks()[track_].name;
        frames_.clear();
        for (u32 at = node; at; at = nodes_[at].parent) frames_.push_back({shown(nodes_[at].name), {}, {}, 0});
        frames_.push_back({track, {}, {}, 0});
        out_.add(frames_, n.weight, track_ + 1, track, static_cast<double>(n.t) * 1e-9);
        n.weight = 0;
        if (part_ && ++told_ == kSamples) told_ = 0, part_ *= 2;
    }

    const std::string& shown(u32 name) {
        const auto [it, fresh] = shown_.try_emplace(name);
        if (fresh) it->second = trace_short_name(ix_.name_of(name));
        return it->second;  // (a map's: it stays where it is)
    }

    const TraceIndex& ix_;
    u64 lo_, hi_, part_ = 0, told_ = 0;
    Profile& out_;
    u32 track_ = 0;
    std::vector<Open> open_;  // each row's last
    std::vector<Node> nodes_;
    std::unordered_map<u64, u32> kids_;
    std::unordered_map<u32, std::string> shown_;
    std::vector<Profile::Frame> frames_;
};

}  // namespace

std::shared_ptr<Profile> trace_profile(const TraceIndex& ix, const TraceAbout& about, double a, double b, const std::stop_token& stop) {
    auto p = std::make_shared<Profile>();
    p->program = about.program;
    p->host = about.host;
    p->backend = about.kind + " \xC2\xB7 " + trace_moment(a, about.unit) + " \xE2\x80\x93 " + trace_moment(b, about.unit) + " of the trace";
    p->kind = "trace";
    p->unit = about.unit.empty() ? "ns" : about.unit;
    if (about.unit.empty()) p->seconds = (b - a) * 1e-9;
    if (!RangeProfile(ix, a <= 0 ? 0 : static_cast<u64>(a), b <= 0 ? 0 : static_cast<u64>(b), p.get()).run(stop)) return nullptr;
    return p;
}

}  // namespace blit

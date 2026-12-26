#include "tracecalls.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>

#include "fnv.hpp"
#include "framename.hpp"
#include "seqtrace.hpp"
#include "traceview.hpp"

namespace blit {

namespace {

constexpr u32 kNone = ~0u;
constexpr size_t kDeepest = 48;       // (calls nested deeper than this are counted, not kept)
constexpr size_t kPeriod = 32;        // (the longest run of calls looked for repeating)
constexpr int kRounds = 6;              // (a loop found may make another: looked for again this often)
constexpr size_t kLeastDepth = 3;     // (cut no shallower than this while calls still have their names)
constexpr const char* kTimes = "\xC3\x97";
constexpr const char* kBetween = " \xC2\xB7 ";

std::string commas(u64 n) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3;) i -= 3, s.insert(i, ",");
    return s;
}

std::string calls_of(u64 n) { return commas(n) + (n == 1 ? " call" : " calls"); }

bool digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); }

std::string_view base_of(std::string_view path) { return path.substr(path.find_last_of("/\\") + 1); }

// "/w/net/http.cpp": "http" (a header and its source are one module).
std::string stem_of(std::string_view path) {
    const std::string_view b = base_of(path);
    const size_t dot = b.rfind('.');
    return std::string(dot == std::string_view::npos || dot == 0 ? b : b.substr(0, dot));
}

// A span's place, "file:line".
std::string_view place_file(std::string_view place, u32* line = nullptr) {
    const size_t colon = place.rfind(':');
    if (colon == std::string_view::npos || !digits(place.substr(colon + 1))) return place;
    if (line) *line = static_cast<u32>(std::strtoul(std::string(place.substr(colon + 1)).c_str(), nullptr, 10));
    return place.substr(0, colon);
}

std::string folder_of(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos || slash == 0 ? std::string() : std::string(base_of(path.substr(0, slash)));
}

// The parts GCC adds to a function it copied ("f.part.0", "f.cold").
std::string_view without_clone(std::string_view s) {
    static constexpr std::string_view kClones[] = {"part", "constprop", "isra", "cold", "lto_priv", "llvm"};
    for (;;) {
        const size_t dot = s.rfind('.');
        if (dot == std::string_view::npos || dot == 0) return s;
        const std::string_view last = s.substr(dot + 1);
        if (!digits(last) && std::ranges::find(kClones, last) == std::end(kClones)) return s;
        s = s.substr(0, dot);
    }
}

// Each span's module, by one of the ways: kept by the id of what says it
// (a name, a place, a category), so that a million spans ask a few times.
class SpanModules {
public:
    SpanModules(const TraceIndex& ix, CallsBy by) : ix_(ix), by_(by), track_(ix.tracks().size(), kNone) {
        std::map<std::string, int> same;
        for (const TraceTrack& t : ix.tracks())
            if (t.kind != TraceKind::kGroup) ++same[t.name];
        for (const TraceTrack& t : ix.tracks())  // (two processes' main threads are told apart)
            track_names_.push_back(t.parent >= 0 && same[t.name] > 1 ? ix.tracks()[static_cast<size_t>(t.parent)].name + " \xE2\x80\xBA " + t.name : t.name);
    }
    // Its module; `own`: said by the span itself (else its thread stands for one).
    u32 of(const TraceSpan& s, bool* own = nullptr) {
        const u32 key = by_ == CallsBy::kName ? s.name : by_ == CallsBy::kCategory ? s.cat : by_ == CallsBy::kThread ? 0 : s.place;
        if (key >= known_.size()) known_.resize(key + 1, kUnasked);
        u32& k = known_[key];
        if (k == kUnasked) {
            const std::string& text = ix_.name_of(key);
            std::string m;
            switch (by_) {
                case CallsBy::kName: m = call_module(text); break;
                case CallsBy::kFile: m = stem_of(place_file(text)); break;
                case CallsBy::kFolder: m = folder_of(place_file(text)); break;
                case CallsBy::kCategory: m = text; break;
                case CallsBy::kThread: break;
            }
            k = m.empty() ? kNone : id(m);
        }
        if (own) *own = k != kNone || by_ == CallsBy::kThread;
        if (k != kNone) return k;
        u32& t = track_[s.track];
        if (t == kNone) t = id(track_names_[s.track]);
        return t;
    }
    const std::vector<std::string>& names() const { return names_; }
    const std::string& track_name(u32 track) const { return track_names_[track]; }

private:
    static constexpr u32 kUnasked = kNone - 1;
    u32 id(const std::string& name) {
        const auto [it, fresh] = ids_.try_emplace(name, static_cast<u32>(names_.size()));
        if (fresh) names_.push_back(name);
        return it->second;
    }
    const TraceIndex& ix_;
    CallsBy by_;
    std::vector<u32> known_, track_;
    std::vector<std::string> names_, track_names_;
    std::unordered_map<std::string, u32> ids_;
};

// The trace's calls in the order they were made, those from one of the
// modules `in` says to another: on(span, from, to, async, node, top) for
// each that starts in [t0, t1), `node` what `on` gave for the call it was
// made in (-1: none), `top` the thread the outermost of those is on. It
// gives back what the calls made in this one are to be told.
template <class In, class On>
void walk_calls(const TraceIndex& ix, SpanModules& modules, u64 t0, u64 t1, In in, On on) {
    const std::vector<TraceSpan>& spans = ix.spans();
    std::vector<u32> order(spans.size());
    for (u32 i = 0; i < order.size(); ++i) order[i] = i;
    // (Kept by track, then start, an outer span before those in it.)
    std::ranges::stable_sort(order, {}, [&](u32 i) { return spans[i].t0; });
    struct At {  // whose code runs in a span, as far as the modules chosen know
        u32 module = kNone;
        i32 node = -1;
        u32 top = 0;
        bool async = false;  // (it runs there for a call that did not wait)
    };
    std::vector<At> at(spans.size());
    std::vector<std::vector<u32>> stack(ix.tracks().size());
    std::unordered_map<u64, u32> flows;  // (a flow's first span)
    for (const u32 i : order) {
        const TraceSpan& s = spans[i];
        if (s.t0 >= t1) break;
        std::vector<u32>& st = stack[s.track];
        while (!st.empty()) {
            const TraceSpan& o = spans[st.back()];
            if (s.t1 <= o.t1 && (s.t0 < o.t1 || s.t0 == o.t0)) break;
            st.pop_back();
        }
        At here;
        here.top = s.track;
        if (!st.empty()) here = at[st.back()];
        if (s.corr) {
            const auto [it, first] = flows.try_emplace(s.corr, i);
            if (!first && here.module == kNone && spans[it->second].track != s.track) here = at[it->second], here.async = true;
        }
        st.push_back(i);
        const u32 m = modules.of(s);
        if (in(m)) {
            if (here.module != kNone && here.module != m && s.t0 >= t0) here.node = on(i, here.module, m, here.async, here.node, here.top);
            here.module = m, here.async = false;
        }
        at[i] = here;
    }
}

// ---------------------------------------------------------------- folded

// How alike two calls must be to be one: all that they call too; their
// ends and their names; or their ends alone.
enum class Alike : u8 { kAll, kName, kEnds };

struct Call {
    bool loop = false;    // a run of calls (its kids) made over and over, not one call
    bool mixed = false;   // (whose order varies)
    bool async = false;
    u32 from = 0, to = 0;
    u32 shape = 0;        // what it is alike: the same number, the same shape
    u32 span = kNone;     // the first of those it stands for
    std::vector<u32> names;
    u64 least = 1, most = 1;  // how often, each time it is come to
    u64 total = 1;            // how many in all
    u64 time = 0;             // what they took, together
    std::vector<u32> kids;
};

struct Lane {  // what threads did at once
    std::vector<u32> tracks;
    std::vector<u32> calls;
};

struct KeyHash {
    size_t operator()(const std::vector<u32>& v) const {
        u64 h = kFnvStart;
        for (const u32 x : v) h = fnv1a_step(h, x);
        return static_cast<size_t>(h ^ (h >> 29));
    }
};

class Folder {
public:
    explicit Folder(const TraceIndex& ix) : ix_(ix) {}
    std::vector<Call> calls;
    std::vector<Lane> lanes;
    u64 hidden = 0;  // calls left out

    void set_alike(Alike a) { alike_ = a, shapes_.clear(); }

    void shape(u32 c) {
        Call& x = calls[c];
        key_.clear();
        if (x.loop) {
            key_.push_back(x.mixed ? 1u : 0u);
            for (const u32 k : x.kids) key_.push_back(calls[k].shape);
            if (x.mixed) std::sort(key_.begin() + 1, key_.end());
        } else {
            key_.push_back(x.async ? 3u : 2u);
            key_.push_back(x.from), key_.push_back(x.to);
            if (alike_ != Alike::kEnds) key_.push_back(static_cast<u32>(x.names.size())), key_.insert(key_.end(), x.names.begin(), x.names.end());
            if (alike_ == Alike::kAll)
                for (const u32 k : x.kids) key_.push_back(calls[k].shape);
        }
        x.shape = shapes_.try_emplace(key_, static_cast<u32>(shapes_.size())).first->second;
    }

    // What repeats in a list made loops: a call after its like, then runs of
    // two and more (the shortest first), again until nothing does.
    void fold(std::vector<u32>& list) {
        runs(list);
        bool more = true;
        for (int round = 0; more && round < kRounds; ++round) {
            more = false;
            for (size_t p = 2; p <= kPeriod && 2 * p <= list.size(); ++p)
                while (2 * p <= list.size() && repeats(list, p)) runs(list), more = true;
        }
    }

    // Every list folded again, the innermost first (as calls are alike now).
    void again(std::vector<u32>& list) {
        for (const u32 c : list) {
            std::vector<u32> kids = std::move(calls[c].kids);
            again(kids);
            calls[c].kids = std::move(kids);
            shape(c);
        }
        fold(list);
    }
    void again() {
        for (Lane& l : lanes) again(l.calls);
        fold_lanes();
    }

    // Threads that did the same are one lane.
    void fold_lanes() {
        std::vector<Lane> out;
        for (Lane& l : lanes) {
            const auto same = std::ranges::find_if(out, [&](const Lane& o) { return alike(o.calls, l.calls); });
            if (same == out.end()) {
                out.push_back(std::move(l));
                continue;
            }
            same->tracks.insert(same->tracks.end(), l.tracks.begin(), l.tracks.end());
            for (size_t k = 0; k < l.calls.size(); ++k) absorb(same->calls[k], l.calls[k], false);
        }
        lanes = std::move(out);
    }

    // Lists of more than `most` rows as each call once, in no order.
    void unorder(std::vector<u32>& list, size_t most) {
        for (const u32 c : list) {
            std::vector<u32> kids = std::move(calls[c].kids);
            unorder(kids, most);
            calls[c].kids = std::move(kids);
            shape(c);
        }
        if (rows(list) <= most) return;
        std::vector<u32> flat;
        flatten(list, 1, 1, &flat);
        const size_t before = flat.size();
        gather(flat);
        if (flat.size() == before && before == list.size()) return;  // (each is there once: nothing gained)
        if (flat.size() > 1) {
            Call l;
            l.loop = l.mixed = true;
            l.span = calls[flat.front()].span;
            l.kids = std::move(flat);
            flat = {add(std::move(l))};
        }
        list = std::move(flat);
    }
    void unorder(size_t most) {
        for (Lane& l : lanes) unorder(l.calls, most);
        fold_lanes();
    }

    // Calls nested deeper than `depth` left out.
    void cut(std::vector<u32>& list, size_t depth) {
        for (const u32 c : list) {
            const bool loop = calls[c].loop;
            if (!loop && depth <= 1) {
                hidden += total(calls[c].kids);
                calls[c].kids.clear();
            } else {
                std::vector<u32> kids = std::move(calls[c].kids);
                cut(kids, loop ? depth : depth - 1);
                calls[c].kids = std::move(kids);
            }
        }
    }
    void cut(size_t depth) {
        for (Lane& l : lanes) cut(l.calls, depth);
        again();
    }
    size_t depth(const std::vector<u32>& list) const {
        size_t d = 0;
        for (const u32 c : list) d = std::max(d, depth(calls[c].kids) + (calls[c].loop ? 0 : 1));
        return d;
    }
    size_t depth() const {
        size_t d = 0;
        for (const Lane& l : lanes) d = std::max(d, depth(l.calls));
        return d;
    }

    // How many calls are nested deeper than `depth`.
    u64 deeper(const std::vector<u32>& list, size_t depth) const {
        u64 n = 0;
        for (const u32 c : list) {
            if (!calls[c].loop && depth <= 1) n += total(calls[c].kids);
            else n += deeper(calls[c].kids, calls[c].loop ? depth : depth - 1);
        }
        return n;
    }
    u64 deeper(size_t depth) const {
        u64 n = 0;
        for (const Lane& l : lanes) n += deeper(l.calls, depth);
        return n;
    }

    // No call inside another any more: each once, how often it was made in
    // all (and the threads together, where there are many).
    void lift() {
        if (lanes.size() > 3) {
            Lane all;
            for (Lane& l : lanes) {
                all.tracks.insert(all.tracks.end(), l.tracks.begin(), l.tracks.end());
                all.calls.insert(all.calls.end(), l.calls.begin(), l.calls.end());
            }
            lanes = {std::move(all)};
        }
        for (Lane& l : lanes) {
            std::vector<u32> flat;
            flat_calls(l.calls, &flat);
            for (const u32 c : flat) calls[c].kids.clear(), calls[c].least = calls[c].most = calls[c].total, shape(c);
            gather(flat);
            Call loop;
            loop.loop = loop.mixed = true;
            loop.span = calls[flat.front()].span;
            loop.kids = std::move(flat);
            l.calls = {add(std::move(loop))};
        }
    }

    // The last resort: the most frequent calls alone.
    void keep(size_t most) {
        std::vector<u32> leaves;
        for (const Lane& l : lanes) flat_calls(l.calls, &leaves);
        const size_t frames = 2 * lanes.size();  // (a lane, and the loop in it)
        const size_t room = most > frames + 1 ? most - frames : 1;
        if (leaves.size() <= room) return;
        std::ranges::stable_sort(leaves, std::greater{}, [&](u32 c) { return calls[c].total; });
        const std::set<u32> gone(leaves.begin() + static_cast<std::ptrdiff_t>(room), leaves.end());
        for (Lane& l : lanes) drop(l.calls, gone);
        std::erase_if(lanes, [](const Lane& l) { return l.calls.empty(); });
    }

    size_t rows(const std::vector<u32>& list) const {
        size_t n = 0;
        for (const u32 c : list) {
            const Call& x = calls[c];
            const bool framed = x.mixed || x.least != 1 || x.most != 1;
            if (x.loop) n += rows(x.kids) + (framed ? 1 : 0);
            else n += x.kids.empty() ? 1 : 1 + rows(x.kids) + (x.async ? 0 : 1) + (framed ? 1 : 0);
        }
        return n;
    }
    size_t rows() const {
        size_t n = lanes.size() > 1 ? lanes.size() : 0;
        for (const Lane& l : lanes) n += rows(l.calls);
        return n;
    }

    u32 add(Call c) {
        calls.push_back(std::move(c));
        shape(static_cast<u32>(calls.size() - 1));
        return static_cast<u32>(calls.size() - 1);
    }

private:
    bool alike(const std::vector<u32>& a, const std::vector<u32>& b) const {
        return a.size() == b.size() && std::ranges::equal(a, b, {}, [&](u32 c) { return calls[c].shape; }, [&](u32 c) { return calls[c].shape; });
    }

    // Call b made one with a, its like: after it (`after`: how often adds
    // up), or in its place another time round (how often is from the least
    // to the most of the two).
    void absorb(u32 a, u32 b, bool after) {
        Call &x = calls[a], &y = calls[b];
        if (after) x.least += y.least, x.most += y.most;
        else x.least = std::min(x.least, y.least), x.most = std::max(x.most, y.most);
        x.total += y.total, x.time += y.time;
        if (y.span < kNone && (x.span == kNone || ix_.spans()[y.span].t0 < ix_.spans()[x.span].t0)) x.span = y.span;
        if (alike_ == Alike::kEnds)
            for (const u32 n : y.names)
                if (std::ranges::find(x.names, n) == x.names.end()) x.names.push_back(n);
        std::vector<u32> mine = std::move(x.kids), theirs = std::move(y.kids);
        y.kids.clear();
        if (alike(mine, theirs)) {
            for (size_t k = 0; k < mine.size(); ++k) absorb(mine[k], theirs[k], false);
        } else {
            unite(mine, std::move(theirs));
            if (!calls[a].loop) fold(mine);
        }
        calls[a].kids = std::move(mine);
    }

    // Two lists that differ made one: what is in only one of them is there
    // sometimes (its least is 0).
    void unite(std::vector<u32>& mine, std::vector<u32> theirs) {
        gather(mine), gather(theirs);
        std::vector<bool> both(mine.size(), false);
        size_t at = 0;
        for (const u32 t : theirs) {
            const auto same = std::ranges::find(mine, calls[t].shape, [&](u32 c) { return calls[c].shape; });
            if (same != mine.end()) {
                const size_t k = static_cast<size_t>(same - mine.begin());
                absorb(mine[k], t, false);
                both[k] = true;
                at = std::max(at, k + 1);
                continue;
            }
            calls[t].least = 0;
            mine.insert(mine.begin() + static_cast<std::ptrdiff_t>(at), t);
            both.insert(both.begin() + static_cast<std::ptrdiff_t>(at), true);
            ++at;
        }
        for (size_t k = 0; k < mine.size(); ++k)
            if (!both[k]) calls[mine[k]].least = 0;
    }

    // Each shape in a list once, where it first is.
    void gather(std::vector<u32>& list) {
        std::unordered_map<u32, u32> first;
        std::vector<u32> out;
        for (const u32 c : list) {
            const auto [it, fresh] = first.try_emplace(calls[c].shape, c);
            if (fresh) out.push_back(c);
            else absorb(it->second, c, true);
        }
        list = std::move(out);
    }

    void flatten(const std::vector<u32>& list, u64 least, u64 most, std::vector<u32>* out) {
        for (const u32 c : list) {
            Call& x = calls[c];
            if (x.loop) {
                flatten(x.kids, least * x.least, most * x.most, out);
                continue;
            }
            x.least *= least, x.most *= most;
            out->push_back(c);
        }
    }

    void flat_calls(const std::vector<u32>& list, std::vector<u32>* out) const {
        for (const u32 c : list) {
            if (!calls[c].loop) out->push_back(c);
            flat_calls(calls[c].kids, out);
        }
    }

    void drop(std::vector<u32>& list, const std::set<u32>& gone) {
        std::vector<u32> out;
        for (const u32 c : list) {
            if (gone.contains(c)) {
                hidden += calls[c].total + total(calls[c].kids);
                continue;
            }
            std::vector<u32> kids = std::move(calls[c].kids);
            drop(kids, gone);
            calls[c].kids = std::move(kids);
            if (!calls[c].loop || !calls[c].kids.empty()) out.push_back(c);
        }
        list = std::move(out);
    }

    u64 total(const std::vector<u32>& list) const {
        u64 n = 0;
        for (const u32 c : list) n += (calls[c].loop ? 0 : calls[c].total) + total(calls[c].kids);
        return n;
    }

    void runs(std::vector<u32>& list) {
        size_t n = 0;
        for (size_t i = 0; i < list.size(); ++i)
            if (n && calls[list[n - 1]].shape == calls[list[i]].shape) absorb(list[n - 1], list[i], true);
            else list[n++] = list[i];
        list.resize(n);
    }

    // Runs of `p` calls that come twice or more made a loop each; and where
    // such a run is there once, a loop of one, so that what holds it is
    // alike however often it went round.
    bool repeats(std::vector<u32>& list, size_t p) {
        auto same = [&](const std::vector<u32>& l, size_t a, size_t b) {
            for (size_t k = 0; k < p; ++k)
                if (calls[l[a + k]].shape != calls[l[b + k]].shape) return false;
            return true;
        };
        // (What itself repeats, since a run in it was folded, waits for the
        // next round, which finds the shorter one: A B, not A B A B.)
        auto shorter = [&](const std::vector<u32>& l, size_t at) {
            for (size_t q = 2; 2 * q <= p; ++q) {
                if (p % q) continue;
                size_t k = q;
                while (k < p && calls[l[at + k]].shape == calls[l[at + k - q]].shape) ++k;
                if (k == p) return true;
            }
            return false;
        };
        std::vector<u32> out;
        std::unordered_multimap<u32, std::vector<u32>> bodies;  // (by their first call's shape)
        for (size_t i = 0; i < list.size();) {
            if (i + 2 * p > list.size() || !same(list, i, i + p) || shorter(list, i)) {
                out.push_back(list[i++]);
                continue;
            }
            const u32 loop = looped(list, i, p);
            size_t j = i + p;
            for (; j + p <= list.size() && same(list, i, j); j += p) {
                const std::vector<u32> body(list.begin() + static_cast<std::ptrdiff_t>(j), list.begin() + static_cast<std::ptrdiff_t>(j + p));
                ++calls[loop].least, ++calls[loop].most;
                for (size_t k = 0; k < p; ++k) absorb(list[i + k], body[k], false);
            }
            std::vector<u32> shapes;
            for (size_t k = 0; k < p; ++k) shapes.push_back(calls[list[i + k]].shape);
            bool had = false;
            for (auto [it, end] = bodies.equal_range(shapes[0]); it != end; ++it) had |= it->second == shapes;
            if (!had) bodies.emplace(shapes[0], std::move(shapes));
            out.push_back(loop);
            i = j;
        }
        if (bodies.empty()) return false;
        list.clear();
        for (size_t i = 0; i < out.size();) {
            bool made = false;
            if (i + p <= out.size())
                for (auto [it, end] = bodies.equal_range(calls[out[i]].shape); it != end && !made; ++it) {
                    size_t k = 0;
                    while (k < p && calls[out[i + k]].shape == it->second[k]) ++k;
                    made = k == p;
                }
            if (made) list.push_back(looped(out, i, p)), i += p;
            else list.push_back(out[i++]);
        }
        return true;
    }

    u32 looped(const std::vector<u32>& list, size_t at, size_t p) {
        Call l;
        l.loop = true;
        l.span = calls[list[at]].span;
        l.kids.assign(list.begin() + static_cast<std::ptrdiff_t>(at), list.begin() + static_cast<std::ptrdiff_t>(at + p));
        return add(std::move(l));
    }

    const TraceIndex& ix_;
    Alike alike_ = Alike::kAll;
    std::unordered_map<std::vector<u32>, u32, KeyHash> shapes_;
    std::vector<u32> key_;
};

// ---------------------------------------------------------------- written

class Writer {
public:
    Writer(const TraceIndex& ix, const CallsAsk& ask, const SpanModules& modules, const Folder& f, CallsDrawn* out)
        : ix_(ix), ask_(ask), modules_(modules), f_(f), out_(out) {}

    void write() {
        const bool par = f_.lanes.size() > 1;
        for (size_t k = 0; k < f_.lanes.size(); ++k) {
            const Lane& l = f_.lanes[k];
            if (par) {
                if (k) --deep_;
                open((k ? "and " : "par ") + seq_escape(threads(l)));
            }
            list(l.calls);
        }
        if (par) end();
        if (f_.hidden && !who_.empty())
            line("Note over p0" + (who_.size() > 1 ? ",p" + std::to_string(who_.size() - 1) : std::string()) + ": " + calls_of(f_.hidden) + " more, not shown");
        out_->mermaid = "sequenceDiagram\n";
        for (size_t k = 0; k < who_.size(); ++k) out_->mermaid += "    participant p" + std::to_string(k) + " as " + seq_escape(seq_cut(modules_.names()[who_[k]])) + "\n";
        out_->mermaid += body_;
    }
    size_t participants() const { return who_.size(); }

private:
    void line(const std::string& s) { body_ += std::string(4 * (1 + deep_), ' ') + s + "\n"; }
    void open(const std::string& what) { line(what), ++event_, ++deep_; }
    void end() { --deep_, line("end"), ++event_; }

    std::string who(u32 module) {
        size_t k = static_cast<size_t>(std::ranges::find(who_, module) - who_.begin());
        if (k == who_.size()) who_.push_back(module);
        return "p" + std::to_string(k);
    }

    std::string threads(const Lane& l) const {
        std::string s;
        const size_t shown = l.tracks.size() > 3 ? 2 : l.tracks.size();
        for (size_t k = 0; k < shown; ++k) s += (k ? ", " : "") + modules_.track_name(l.tracks[k]);
        if (shown < l.tracks.size()) s += " and " + std::to_string(l.tracks.size() - shown) + " more";
        return s;
    }

    // "×12", "×2 to 9", "×0 to 9" ("": once).
    static std::string often(const Call& c) {
        if (c.least == 1 && c.most == 1) return {};
        if (c.least == 0 && c.most == 1) return "(sometimes)";
        return kTimes + (c.least == c.most ? commas(c.most) : commas(c.least) + " to " + commas(c.most));
    }
    static std::string frame(const Call& c) {
        if (c.least == 0 && c.most == 1) return "opt";
        const std::string n = c.least == c.most ? commas(c.most) : c.least == 0 ? "up to " + commas(c.most) : commas(c.least) + " to " + commas(c.most);
        return "loop " + n + (c.most == 1 ? " time" : " times");
    }

    std::string names(const Call& c, size_t most) const {
        std::string s;
        const size_t shown = c.names.size() > most + 1 ? most : c.names.size();
        for (size_t k = 0; k < shown; ++k) {
            std::string rest;
            const std::string& whole = ix_.name_of(c.names[k]);
            call_module(whole, &rest);
            s += (k ? ", " : "") + (rest.empty() ? whole : rest);
        }
        if (shown < c.names.size()) s += " and " + commas(c.names.size() - shown) + " more";
        return s;
    }

    void node(const Call& c, const std::string& about) {
        DiagramNode n;
        n.id = "call:" + std::to_string(event_);
        n.about = about;
        const TraceSpan& s = ix_.spans()[c.span];
        if (s.place) {
            n.line = 1;
            n.file = std::string(place_file(ix_.name_of(s.place), &n.line));
        }
        DiagramPlace p;
        p.tab = ask_.tab, p.span = c.span;
        n.lines.push_back(p);
        out_->nodes.push_back(std::move(n));
    }

    void list(const std::vector<u32>& calls) {
        for (const u32 k : calls) {
            const Call& c = f_.calls[k];
            if (c.loop) loop(c);
            else call(c);
        }
    }

    void loop(const Call& c) {
        const bool often = c.least != 1 || c.most != 1;
        if (c.mixed) open(often ? frame(c) + ", in an order that varies" : "loop in an order that varies");
        else if (often) open(frame(c));
        list(c.kids);
        if (c.mixed || often) end();
    }

    void call(const Call& c) {
        const bool framed = !c.kids.empty() && (c.least != 1 || c.most != 1);
        if (framed) open(frame(c));
        const std::string a = who(c.from), b = who(c.to);
        const std::string each = trace_time(static_cast<double>(c.time) / static_cast<double>(std::max<u64>(1, c.total)), ask_.unit);
        const std::string mean = c.total > 1 ? each + " on average" : each;
        const std::string& from = modules_.names()[c.from];
        const std::string& to = modules_.names()[c.to];
        const TraceSpan& s = ix_.spans()[c.span];
        const std::string about = from + " \xE2\x86\x92 " + to + ": " + names(c, 8) + kBetween + calls_of(c.total) + ", " + mean + kBetween + (c.total > 1 ? "the first at " : "at ") +
                                  trace_moment(static_cast<double>(s.t0), ask_.unit) + " on " + modules_.track_name(s.track);
        std::string text = seq_cut(names(c, 3));
        if (c.kids.empty())
            if (const std::string n = often(c); !n.empty()) text += " " + n;
        node(c, about);
        line(a + (c.async ? "-)" : "->>") + (c.kids.empty() ? "" : "+") + b + ": " + seq_escape(text));
        ++event_;
        if (!c.kids.empty()) {
            list(c.kids);
            if (c.async) {
                line("deactivate " + b);
            } else {
                node(c, "back from " + about);
                line(b + "-->>-" + a + ": " + seq_escape(mean));
            }
            ++event_;
        }
        if (framed) end();
    }

    const TraceIndex& ix_;
    const CallsAsk& ask_;
    const SpanModules& modules_;
    const Folder& f_;
    CallsDrawn* out_;
    std::string body_;
    std::vector<u32> who_;
    size_t event_ = 0, deep_ = 0;  // (its messages, notes and frames so far, as sequence.cpp counts them; frames open)
};

}  // namespace

const char* calls_by_word(CallsBy by) {
    switch (by) {
        case CallsBy::kName: return "namespace, class or library";
        case CallsBy::kFile: return "source file";
        case CallsBy::kFolder: return "source folder";
        case CallsBy::kCategory: return "category";
        case CallsBy::kThread: return "thread";
    }
    return "";
}

std::string call_module(std::string_view name, std::string* rest) {
    auto said = [&](std::string_view module, std::string_view r) {
        if (rest) *rest = std::string(r);
        return std::string(module);
    };
    // "run (/w/app.py:12)" (VizTracer's), "app.py(12): run" (PyTorch's).
    if (const size_t open = frame_place_open(name); open != std::string_view::npos && open > 0 && name.ends_with(")")) {
        const std::string_view in = name.substr(open + 2, name.size() - open - 3);
        const size_t colon = in.rfind(':');
        if (colon != std::string_view::npos && colon > 0 && digits(in.substr(colon + 1))) return said(stem_of(in.substr(0, colon)), name.substr(0, open));
    }
    if (const size_t close = name.find("): "); close != std::string_view::npos) {
        const size_t open = name.rfind('(', close);
        if (open != std::string_view::npos && open > 0 && digits(name.substr(open + 1, close - open - 1))) return said(stem_of(name.substr(0, open)), name.substr(close + 3));
    }
    // "libz.so.1!inflate", "libz`inflate"; "uart.c:send".
    if (const size_t bang = name.find_first_of("!`"); bang != std::string_view::npos && bang > 0 && bang + 1 < name.size() && name[bang + 1] != '=' && !name.substr(0, bang).ends_with("operator"))
        return said(base_of(name.substr(0, bang)), trace_short_name(name.substr(bang + 1)));
    if (const size_t colon = name.find(':'); colon != std::string_view::npos && colon > 0 && colon + 1 < name.size() && name[colon + 1] != ':' && name[colon + 1] != ' ' && !digits(name.substr(colon + 1))) {
        const std::string_view file = name.substr(0, colon);
        if (file.find('.') != std::string_view::npos && file.find_first_of(" (<") == std::string_view::npos) return said(stem_of(file), trace_short_name(name.substr(colon + 1)));
    }
    const std::string whole = trace_short_name(name);
    const std::string_view s = without_clone(whole);
    if (s.find(' ') != std::string_view::npos && s.find("::") == std::string_view::npos) return said({}, s);  // (words, not a name)
    size_t scope = std::string_view::npos;
    int angle = 0;
    for (size_t i = 0; i + 1 < s.size(); ++i) {
        if (s[i] == '<') ++angle;
        else if (s[i] == '>' && angle) --angle;
        else if (!angle && s[i] == ':' && s[i + 1] == ':') scope = i++;
    }
    if (scope != std::string_view::npos && scope > 0 && scope + 2 < s.size()) return said(s.substr(0, scope), s.substr(scope + 2));
    if (s.starts_with('/')) return said({}, s);
    const size_t slash = s.rfind('/'), dot = s.rfind('.');
    if (dot != std::string_view::npos && dot > 0 && dot + 1 < s.size() && (slash == std::string_view::npos || dot > slash + 1)) return said(s.substr(0, dot), s.substr(dot + 1));
    if (slash != std::string_view::npos && slash > 0 && slash + 1 < s.size()) return said(s.substr(0, slash), s.substr(slash + 1));
    return said({}, s);
}

namespace {

// How a way tells the spans apart: for how many it names a module, and how many it names.
void told(const TraceIndex& ix, CallsBy by, size_t* own, size_t* modules) {
    SpanModules m(ix, by);
    *own = 0;
    for (const TraceSpan& s : ix.spans()) {
        bool mine = false;
        m.of(s, &mine);
        *own += mine;
    }
    *modules = m.names().size();
}

}  // namespace

CallsBy calls_by_best(const TraceIndex& ix) {
    for (const CallsBy by : kCallsBy) {
        size_t own = 0, n = 0;
        told(ix, by, &own, &n);
        if (n >= 2 && own * 2 >= ix.spans().size()) return by;
    }
    return CallsBy::kThread;
}

CallModules trace_modules(const TraceIndex& ix, CallsBy by, u64 t0, u64 t1) {
    CallModules out;
    out.by = by;
    SpanModules modules(ix, by);
    std::unordered_map<u64, u64> pairs;
    walk_calls(ix, modules, t0, t1, [](u32) { return true; }, [&](u32, u32 from, u32 to, bool, i32, u32) {
        ++pairs[static_cast<u64>(from) << 32 | to];
        return -1;
    });
    std::vector<CallModule> all(modules.names().size());
    for (size_t k = 0; k < all.size(); ++k) all[k].name = modules.names()[k];
    for (const auto& [ends, n] : pairs) all[ends >> 32].out += n, all[ends & kNone].in += n;
    std::vector<u32> order, place(all.size(), kNone);
    for (u32 k = 0; k < all.size(); ++k)
        if (all[k].in + all[k].out) order.push_back(k);
    std::ranges::sort(order, [&](u32 a, u32 b) {
        const u64 x = all[a].in + all[a].out, y = all[b].in + all[b].out;
        return x != y ? x > y : all[a].name < all[b].name;
    });
    for (const u32 k : order) place[k] = static_cast<u32>(out.modules.size()), out.modules.push_back(all[k]);
    for (const auto& [ends, n] : pairs) out.pairs.push_back({place[ends >> 32], place[ends & kNone], n});
    std::ranges::sort(out.pairs, [](const CallModules::Pair& a, const CallModules::Pair& b) { return a.calls != b.calls ? a.calls > b.calls : a.from != b.from ? a.from < b.from : a.to < b.to; });
    for (const CallsBy other : kCallsBy) {
        if (other == by) continue;
        size_t own = 0, n = 0;
        told(ix, other, &own, &n);
        if (own && n >= 2) out.others.push_back(other);
    }
    return out;
}

std::vector<std::string> calls_start(const CallModules& m) {
    if (m.pairs.empty()) return {};
    std::vector<u32> in{m.pairs[0].from, m.pairs[0].to};
    while (in.size() < kCallsModules) {  // (the next: the one with the most calls with those there are)
        std::map<u32, u64> with;
        for (const CallModules::Pair& p : m.pairs) {
            const bool a = std::ranges::find(in, p.from) != in.end(), b = std::ranges::find(in, p.to) != in.end();
            if (a != b) with[a ? p.to : p.from] += p.calls;
        }
        if (with.empty()) break;
        in.push_back(std::ranges::max_element(with, [](const auto& a, const auto& b) { return a.second < b.second; })->first);
    }
    std::vector<std::string> out;
    for (const u32 k : in) out.push_back(m.modules[k].name);
    return out;
}

std::vector<std::string> calls_round(const CallModules& m, size_t one) {
    std::map<u32, u64> with;
    for (const CallModules::Pair& p : m.pairs)
        if (p.from == one || p.to == one) with[p.from == one ? p.to : p.from] += p.calls;
    std::vector<std::pair<u32, u64>> most(with.begin(), with.end());
    std::ranges::stable_sort(most, std::greater{}, &std::pair<u32, u64>::second);
    std::vector<std::string> out{m.modules[one].name};
    for (const auto& [k, n] : most)
        if (out.size() < kCallsModules + 2) out.push_back(m.modules[k].name);
    return out;
}

CallsDrawn trace_calls(const TraceIndex& ix, const CallsAsk& ask) {
    CallsDrawn out;
    SpanModules modules(ix, ask.by);
    const std::set<std::string, std::less<>> want(ask.modules.begin(), ask.modules.end());
    std::vector<u8> in;  // (by module: 0 not asked yet, 1 chosen, 2 not)
    auto chosen = [&](u32 m) {
        if (m >= in.size()) in.resize(m + 1, 0);
        if (!in[m]) in[m] = want.contains(modules.names()[m]) ? 1 : 2;
        return in[m] == 1;
    };
    struct Node {
        u32 span = 0, from = 0, to = 0, top = 0;
        i32 parent = -1;
        u8 depth = 1;
        bool async = false;
    };
    std::vector<Node> nodes;
    Folder f(ix);
    walk_calls(ix, modules, ask.t0, ask.t1, chosen, [&](u32 span, u32 from, u32 to, bool async, i32 parent, u32 top) {
        ++out.calls;
        const size_t depth = parent < 0 ? 1 : nodes[static_cast<size_t>(parent)].depth + size_t{1};
        if (depth > kDeepest) return ++f.hidden, parent;
        nodes.push_back({span, from, to, top, parent, static_cast<u8>(depth), async});
        return static_cast<i32>(nodes.size() - 1);
    });

    // From the last call back: each one's own calls are all there by then.
    std::vector<std::vector<u32>> kids(nodes.size());
    std::map<u32, std::vector<u32>> tops;
    f.calls.reserve(nodes.size());
    for (size_t i = nodes.size(); i-- > 0;) {
        const Node& n = nodes[i];
        const TraceSpan& s = ix.spans()[n.span];
        Call c;
        c.async = n.async, c.from = n.from, c.to = n.to, c.span = n.span, c.names = {s.name}, c.time = s.t1 - s.t0;
        c.kids = std::move(kids[i]);
        std::ranges::reverse(c.kids);
        f.fold(c.kids);
        const u32 made = f.add(std::move(c));
        (n.parent >= 0 ? kids[static_cast<size_t>(n.parent)] : tops[n.top]).push_back(made);
    }
    for (auto& [track, calls] : tops) {
        std::ranges::reverse(calls);
        f.fold(calls);
        f.lanes.push_back({{track}, std::move(calls)});
    }
    auto start = [&](const Lane& l) { return ix.spans()[f.calls[l.calls.front()].span].t0; };
    std::ranges::stable_sort(f.lanes, {}, start);
    f.fold_lanes();

    // Made smaller until it fits.
    std::vector<std::string> did;
    const size_t most = std::max<size_t>(ask.rows, 4);
    auto fits = [&] { return f.rows() <= most; };
    if (!fits()) {
        did.push_back("calls that differ only in what they call are one");
        f.set_alike(Alike::kName), f.again();
    }
    if (!fits()) {
        did.push_back("where the order varies each call is said once");
        f.unorder(8);
        if (!fits()) f.unorder(2);
    }
    // (Few deep ones may be left out; where most are deep, they are not.)
    if (!fits() && f.deeper(kLeastDepth) <= out.calls / 10) {
        const u64 deep = f.hidden;
        for (size_t d = std::min<size_t>(f.depth(), 8); !fits() && d-- > kLeastDepth;) f.cut(d), f.unorder(2);
        if (f.hidden > deep) did.push_back("the deepest calls are left out");
    }
    if (!fits()) {
        did.push_back("the calls between two modules are one arrow");
        f.set_alike(Alike::kEnds), f.again(), f.unorder(2);
    }
    if (!fits()) {
        did.push_back("calls made in others are said beside them");
        f.lift();
    }
    if (!fits()) {
        did.push_back("the rarest calls are left out");
        f.keep(most);
    }

    out.rows = f.rows();
    Writer w(ix, ask, modules, f, &out);
    w.write();
    if (!out.calls) return out;
    out.about = calls_of(out.calls) + " between " + std::to_string(w.participants()) + " modules (by " + calls_by_word(ask.by) + ")";
    for (size_t k = 0; k < did.size(); ++k) out.about += (k ? "; " : "\nTo fit a page: ") + did[k];
    if (!did.empty()) out.about += ".";
    std::string quiet;
    for (const std::string& m : ask.modules)
        if (out.mermaid.find(" as " + seq_escape(seq_cut(m)) + "\n") == std::string::npos) quiet += (quiet.empty() ? "" : ", ") + m;
    if (!quiet.empty()) out.about += "\nNo calls shown to or from " + quiet + ".";
    return out;
}

}  // namespace blit

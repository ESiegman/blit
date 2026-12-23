#include "trigsamples.hpp"

#include <algorithm>
#include <cctype>

#include "wave.hpp"

namespace blit {

namespace {

constexpr u64 kMostSamples = 1ull << 28;

bool one_bit(const Wave& w, const WaveVar& v) { return v.lane < w.lanes.size() && w.lanes[v.lane].kind() == LaneKind::kBits && w.lanes[v.lane].width() == 1; }

// A variable by a name as a sequence has it.
i64 var_of(const Wave& w, std::string_view name, std::string* why) {
    std::vector<TrigSignal> signals;
    std::vector<u32> vars;
    for (u32 i = 0; i < w.vars.size(); ++i) {
        const WaveVar& v = w.vars[i];
        if (v.lane >= w.lanes.size()) continue;
        std::vector<TrigSignal> only{{w.path(i), v.width}};
        if (trig_signal(only, name, nullptr) < 0) continue;
        signals.push_back(std::move(only[0]));
        vars.push_back(i);
    }
    const int at = trig_signal(signals, name, why);
    if (at >= 0) return vars[static_cast<size_t>(at)];
    // (A signal the dump has under several names is one.)
    if (!vars.empty() && std::ranges::all_of(vars, [&](u32 v) { return w.vars[v].lane == w.vars[vars[0]].lane; })) return vars[0];
    return -1;
}

// How a kind of dump is sampled: at which of its times each sample's values
// are read, and which time the sample is said to be at.
struct Sampling {
    std::vector<u64> read, at;
    std::vector<u64> triggers;  // the times it triggered at
    std::string what;
};
struct Kind {
    bool (*is)(const Wave&);
    bool (*samples)(const Wave&, const std::string& clock, Sampling*, std::string* why);
};

bool ila_samples(const Wave& w, const std::string&, Sampling* s, std::string*) {
    if (!w.lanes.empty())
        for (u64 t = w.start; t <= w.end && s->read.size() < kMostSamples; ++t) s->read.push_back(t);
    s->at = s->read;
    s->triggers = w.triggers;
    s->what = "the capture's samples";
    return true;
}

// LiteScope's own dump (its clock and its trigger's mark beside the probes): a
// sample every two units, its clock high in the first.
bool litescope_samples(const Wave& w, const std::string&, Sampling* s, std::string*) {
    for (u64 t = 1; t <= w.end && s->read.size() < kMostSamples; t += 2) s->read.push_back(t), s->at.push_back(t - 1);
    s->what = "the capture's samples";
    // (Its mark is high from the sample it triggered at.)
    if (const i64 v = var_of(w, "scope_trig", nullptr); v >= 0) {
        const Lane& mark = w.lanes[w.vars[static_cast<size_t>(v)].lane];
        for (u64 i = 0; i < mark.size(); ++i)
            if (mark.letter(i, 0) == '1') {
                s->triggers.push_back(mark.time(i));
                break;
            }
    }
    return true;
}

bool clock_edges(const Wave& w, const std::string& clock, Sampling* s, std::string* why) {
    i64 var = -1;
    if (!clock.empty()) {
        var = var_of(w, clock, why);
        if (var < 0) return *why = "The clock: " + *why, false;
        if (!one_bit(w, w.vars[static_cast<size_t>(var)])) return *why = clock + " is no clock: it has " + std::to_string(w.vars[static_cast<size_t>(var)].width) + " bits", false;
    } else {
        // (The one signal named as a clock; where there are several, the caller says which.)
        std::vector<u32> lanes;
        for (u32 i = 0; i < w.vars.size(); ++i) {
            std::string n = w.vars[i].name;
            std::ranges::transform(n, n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!one_bit(w, w.vars[i]) || (n.find("clk") == std::string::npos && n.find("clock") == std::string::npos)) continue;
            if (w.lanes[w.vars[i].lane].size() < 4 || std::ranges::find(lanes, w.vars[i].lane) != lanes.end()) continue;
            if (lanes.empty()) var = i;
            lanes.push_back(w.vars[i].lane);
        }
        if (lanes.size() != 1) return *why = lanes.empty() ? "No clock in the dump: c says which signal's rising edges are the samples" : "The dump has several clocks: c says which one's rising edges are the samples", false;
    }
    const Lane& lane = w.lanes[w.vars[static_cast<size_t>(var)].lane];
    for (u64 i = 1; i < lane.size() && s->read.size() < kMostSamples; ++i) {
        if (lane.letter(i, 0) != '1' || lane.letter(i - 1, 0) != '0') continue;
        const u64 t = lane.time(i);
        // (What a flip-flop takes at the edge: the values just before it.)
        s->read.push_back(t ? t - 1 : 0), s->at.push_back(t);
    }
    s->what = "rising edges of " + w.path(static_cast<u32>(var));
    if (s->read.empty()) return *why = w.path(static_cast<u32>(var)) + " never rises", false;
    return true;
}

constexpr Kind kKinds[] = {
    {[](const Wave& w) { return w.samples; }, ila_samples},
    {[](const Wave& w) { return var_of(w, "scope_clk", nullptr) >= 0 && var_of(w, "scope_trig", nullptr) >= 0; }, litescope_samples},
    {[](const Wave&) { return true; }, clock_edges},
};

}  // namespace

std::vector<TrigSignal> trig_signals(const Wave& w) {
    std::vector<TrigSignal> out;
    for (u32 i = 0; i < w.vars.size(); ++i)
        if (w.vars[i].lane < w.lanes.size() && w.lanes[w.vars[i].lane].kind() == LaneKind::kBits) out.push_back({w.path(i), w.lanes[w.vars[i].lane].width()});
    return out;
}

bool trig_take(const Wave& w, const std::vector<std::string>& names, const std::string& clock, TrigTaken* out, std::string* why) {
    TrigTaken t;
    Sampling s;
    for (const Kind& k : kKinds)
        if (k.is(w)) {
            if (!k.samples(w, clock, &s, why)) return false;
            break;
        }
    if (s.read.empty()) return *why = "The dump has no samples", false;
    t.what = std::move(s.what);
    t.samples.count = s.read.size();
    for (const std::string& name : names) {
        const i64 v = var_of(w, name, why);
        if (v < 0) return false;
        const Lane& lane = w.lanes[w.vars[static_cast<size_t>(v)].lane];
        const std::string path = w.path(static_cast<u32>(v));
        if (lane.kind() != LaneKind::kBits) return *why = path + " has names or text for its values here, not bits", false;
        if (const u32 at = w.vars[static_cast<size_t>(v)].lane; at < w.absent.size() && w.absent[at]) return *why = path + " is not read yet", false;
        TrigSamples::Signal g{{name, lane.width()}, {}};
        std::string bits;
        // (Along the lane's changes and the samples together.)
        for (u64 c = 0, i = 0; c < lane.size() && i < s.read.size(); ++c) {
            const u64 until = c + 1 < lane.size() ? lane.time(c + 1) : ~0ull;
            i = static_cast<u64>(std::lower_bound(s.read.begin() + static_cast<i64>(i), s.read.end(), lane.time(c)) - s.read.begin());
            if (i == s.read.size()) break;
            if (s.read[i] >= until && until != ~0ull) continue;  // (over before the next sample)
            bits.clear();
            lane.format(c, &bits);
            if (!g.changes.empty() && g.changes.back().second == bits) continue;
            g.changes.emplace_back(i, bits);
        }
        t.samples.signals.push_back(std::move(g));
    }
    for (const u64 x : w.windows)
        if (const auto i = std::ranges::lower_bound(s.read, x); i != s.read.end() && i != s.read.begin()) t.samples.windows.push_back(static_cast<u64>(i - s.read.begin()));
    for (const u64 x : s.triggers)
        if (const auto i = std::ranges::lower_bound(s.read, x); i != s.read.end()) t.triggers.push_back(static_cast<u64>(i - s.read.begin()));
    t.times = std::move(s.at);
    *out = std::move(t);
    return true;
}

}  // namespace blit

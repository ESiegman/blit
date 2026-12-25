// A dump's valid/ready handshakes as a run of a model of queues
// (queuemeasure.hpp): a stage's items come where its first handshake
// transfers and leave where its second does, each cycle of their clock.
#include <algorithm>
#include <cmath>
#include <map>

#include "queuemeasure.hpp"
#include "queuemodel.hpp"
#include "strutil.hpp"
#include "waveflow.hpp"

namespace blit {

namespace {

std::string scope_of(const std::string& path) {
    const size_t d = path.rfind('.');
    return d == std::string::npos ? std::string() : path.substr(0, d);
}

std::string leaf_of(const std::string& path) { return path.substr(path.rfind('.') + 1); }  // (npos + 1: 0)

// Whether a handshake is the one a text names: its name as the throughput
// tab has it, its end, or its valid's.
bool is_named(const Wave& w, const WaveHandshake& h, const std::string& text) {
    for (const std::string& path : {h.name, w.path(h.valid), w.path(h.ready)})
        if (path == text || (path.size() > text.size() && path.ends_with(text) && path[path.size() - text.size() - 1] == '.')) return true;
    return false;
}

// Which end of a stage a handshake in its scope is, by its name (1 what
// comes in, 2 what goes out, 0 neither says so).
int end_of(const std::string& name) {
    std::string n = str_lower(leaf_of(name));
    while (!n.empty() && n.back() == '_') n.pop_back();
    static constexpr std::string_view kIn[] = {"s", "in", "i", "slave", "sink", "enq", "wr", "write", "input", "up", "upstream", "s_axis", "push"};
    static constexpr std::string_view kOut[] = {"m", "out", "o", "master", "source", "src", "deq", "rd", "read", "output", "down", "downstream", "m_axis", "pop"};
    auto has = [&](std::string_view word) { return n == word || n.starts_with(std::string(word) + "_") || n.ends_with("_" + std::string(word)); };
    if (std::ranges::any_of(kIn, has)) return 1;
    return std::ranges::any_of(kOut, has) ? 2 : 0;
}

struct Ends {
    int in = -1, out = -1;  // handshakes
    std::string why;
};

Ends ends_of(const QueueNode& q, const Wave& w, const std::vector<WaveHandshake>& hs) {
    Ends e;
    auto find = [&](const std::string& text) {
        for (size_t k = 0; k < hs.size(); ++k)
            if (is_named(w, hs[k], text)) return static_cast<int>(k);
        return -1;
    };
    if (!q.in.empty()) {
        const int first = find(q.in), second = q.out.empty() ? -1 : find(q.out);
        if (first < 0) return e.why = "no handshake " + q.in, e;
        if (!q.out.empty() && second < 0) return e.why = "no handshake " + q.out, e;
        e.in = q.source || q.out.empty() ? -1 : first, e.out = q.out.empty() ? first : second;
        return e;
    }
    if (q.source) return e.why = "give it a name: measured NAME", e;
    // Those in a scope of its name ("tb.dut.parse", "tb.u_parse").
    for (size_t k = 0; k < hs.size(); ++k) {
        const std::string in = leaf_of(scope_of(w.path(hs[k].valid)));
        const std::string low = str_lower(in), name = str_lower(q.name);
        if (low != name && low != "u_" + name && low != "i_" + name && low != name + "_i" && low != name + "_inst") continue;
        const int which = end_of(hs[k].name.empty() ? w.path(hs[k].valid) : hs[k].name);
        if (which == 1 && e.in < 0) e.in = static_cast<int>(k);
        if (which == 2 && e.out < 0) e.out = static_cast<int>(k);
    }
    if (e.in < 0 && e.out < 0) e.why = "no handshakes in a scope " + q.name + " (or name them: measured IN OUT)";
    return e;
}

}  // namespace

std::vector<u32> queue_wave_lanes(const QueueModel& m, const Wave& w) {
    std::vector<u32> out;
    const std::vector<WaveHandshake> hs = wave_handshakes(w);
    for (const QueueNode& q : m.nodes) {
        const Ends e = ends_of(q, w, hs);
        for (const int k : {e.in, e.out}) {
            if (k < 0) continue;
            const WaveHandshake& h = hs[static_cast<size_t>(k)];
            for (const u32 v : {h.valid, h.ready}) out.push_back(w.vars[v].lane);
            if (const i64 c = wave_clock_near(w, scope_of(w.path(h.valid))); c >= 0) out.push_back(w.vars[static_cast<size_t>(c)].lane);
        }
    }
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

QueueMeasured queue_from_waves(const QueueModel& m, const Wave& w, u64 t0, u64 t1) {
    QueueMeasured r;
    r.nodes.resize(m.nodes.size());
    // (A capture's samples are cycles, if the model says how long one is.)
    const double unit = w.samples ? m.cycle : w.unit_mult * std::pow(10.0, w.unit_exp);
    if (unit <= 0) return r.why = "It counts samples, not time: the model needs a clock (clock 100MHz)", r;
    t1 = std::min(t1, w.end);
    if (t1 <= t0) return r.why = "Nothing is in that stretch", r;
    r.seconds = static_cast<double>(t1 - t0) * unit;
    const std::vector<WaveHandshake> hs = wave_handshakes(w);
    if (hs.empty()) return r.why = "It has no valid/ready handshakes", r;

    std::map<i64, std::vector<u64>> clocks;
    // One end: when each item went through, in seconds from t0, and the part of the cycles it was held.
    struct End {
        std::vector<double> at;
        double held = -1;
    };
    auto read = [&](const WaveHandshake& h, End* e) {
        const i64 c = wave_clock_near(w, scope_of(w.path(h.valid)));
        if (c < 0) return false;
        if (!clocks.contains(c)) clocks[c] = wave_edges(w, static_cast<u32>(c));
        std::vector<u64> moved;
        const WaveFlow f = wave_flow(w, h, clocks[c], t0, t1, &moved);
        for (const u64 t : moved) e->at.push_back(static_cast<double>(t - t0) * unit);
        if (f.cycles) e->held = static_cast<double>(f.stalls) / static_cast<double>(f.cycles);
        return true;
    };
    bool any = false;
    for (size_t k = 0; k < m.nodes.size(); ++k) {
        QueueMeasuredNode& n = r.nodes[k];
        const Ends ends = ends_of(m.nodes[k], w, hs);
        if (n.why = ends.why; !n.why.empty()) continue;
        End in, out;
        if ((ends.in >= 0 && !read(hs[static_cast<size_t>(ends.in)], &in)) || (ends.out >= 0 && !read(hs[static_cast<size_t>(ends.out)], &out))) {
            n.why = "no clock in the dump for it (a signal named clk)";
            continue;
        }
        any = true;
        if (ends.in >= 0) n.what = hs[static_cast<size_t>(ends.in)].name, n.full = in.held, n.came = in.at.size(), n.in = static_cast<double>(n.came) / r.seconds;
        if (ends.out >= 0) n.what += (n.what.empty() ? "" : " to ") + hs[static_cast<size_t>(ends.out)].name, n.blocked = out.held, n.left = out.at.size(), n.out = static_cast<double>(n.left) / r.seconds;
        if (ends.in >= 0 && ends.out >= 0) queue_stays(in.at, out.at, 0, r.seconds, &n);
    }
    if (!any) r.why = "None of the stages was found in it";
    return r;
}

}  // namespace blit

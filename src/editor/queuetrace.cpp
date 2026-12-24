// A trace's spans as a run of a model of queues (queuemeasure.hpp): each
// span of a stage's name is one item being served, from its start to its end.
#include <algorithm>
#include <vector>

#include "queuemeasure.hpp"
#include "queuemodel.hpp"
#include "traceindex.hpp"

namespace blit {

QueueMeasured queue_from_trace(const QueueModel& m, const TraceIndex& ix, double t0, double t1) {
    QueueMeasured r;
    r.nodes.resize(m.nodes.size());
    t1 = std::min(t1, static_cast<double>(ix.length())), t0 = std::max(t0, 0.0);
    if (t1 <= t0) return r.why = "Nothing is in that stretch", r;
    r.seconds = (t1 - t0) * 1e-9;

    struct Sum {
        u64 begun = 0, ended = 0;
        double busy = 0, whole = 0;
    };
    // (Names are few beside spans: each is looked at once.)
    std::vector<Sum> of(m.nodes.size());
    std::vector<std::string> what(m.nodes.size());
    std::vector<std::vector<u32>> by_name;
    std::vector<u8> seen;
    for (const TraceSpan& s : ix.spans()) {
        if (s.name >= seen.size()) seen.resize(s.name + 1), by_name.resize(s.name + 1);
        if (!seen[s.name]) {
            seen[s.name] = 1;
            const std::string& name = ix.name_of(s.name);
            for (size_t k = 0; k < m.nodes.size(); ++k) {
                const QueueNode& q = m.nodes[k];
                if (!queue_named(name, q.in.empty() ? q.name : q.in)) continue;
                by_name[s.name].push_back(static_cast<u32>(k));
                if (what[k].empty()) what[k] = name;
                else if (!what[k].ends_with("\xE2\x80\xA6") && what[k] != name) what[k] += ", \xE2\x80\xA6";
            }
        }
        const double a = static_cast<double>(s.t0), b = static_cast<double>(s.t1);
        if ((b <= t0 && a < t0) || a >= t1) continue;
        for (const u32 k : by_name[s.name]) {
            Sum& u = of[k];
            u.busy += std::min(b, t1) - std::max(a, t0);
            if (a >= t0) ++u.begun;
            if (b <= t1) ++u.ended, u.whole += b - a;
        }
    }
    bool any = false;
    for (size_t k = 0; k < m.nodes.size(); ++k) {
        const Sum& u = of[k];
        QueueMeasuredNode& n = r.nodes[k];
        const QueueNode& q = m.nodes[k];
        if (!u.ended) {
            n.why = "no spans named " + (q.in.empty() ? q.name : q.in);
            continue;
        }
        any = true;
        n.what = what[k], n.came = u.begun, n.left = u.ended;
        n.in = static_cast<double>(u.begun) / r.seconds, n.out = static_cast<double>(u.ended) / r.seconds;
        n.serve = u.whole / static_cast<double>(u.ended) * 1e-9;
        n.serving = u.busy / (t1 - t0);
    }
    if (!any) r.why = "None of the stages was found in it (a span of its name, or measured \"NAME\")";
    return r;
}

}  // namespace blit

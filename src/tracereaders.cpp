#include "tracereaders.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

#include "json.hpp"

namespace blit {

namespace {

u64 ns_of(double us) { return us <= 0 ? 0 : static_cast<u64>(std::llround(us * 1000.0)); }

std::string id_text(json::Value v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_number()) return std::to_string(v.integer());
    return {};
}

}  // namespace

bool looks_like_chrome_trace(std::string_view head) {
    const size_t at = head.find_first_not_of(" \t\r\n");
    if (at == std::string_view::npos) return false;
    if (head[at] == '{') return head.find("\"traceEvents\"") != std::string_view::npos;
    return head[at] == '[' && head.find("\"ph\"") != std::string_view::npos;
}

bool read_chrome_trace(std::string_view text, TraceIndex* out, TraceAbout* about, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "not JSON", false;
    json::Value events = doc.root();
    if (events.is_object()) events = events["traceEvents"];
    if (!events.is_array()) return *why = "no traceEvents in it", false;
    about->kind = "Chrome trace JSON";

    // Names first (M events may come anywhere).
    std::map<std::string, std::string> proc_names;
    std::map<std::pair<std::string, std::string>, std::string> thread_names;
    std::map<std::pair<std::string, std::string>, i64> thread_order;
    for (const json::Value e : events) {
        if (e["ph"].str() != "M") continue;
        const std::string pid = id_text(e["pid"]), tid = id_text(e["tid"]);
        const std::string_view what = e["name"].str();
        if (what == "process_name") proc_names[pid] = std::string(e["args"]["name"].str());
        else if (what == "thread_name") thread_names[{pid, tid}] = std::string(e["args"]["name"].str());
        else if (what == "thread_sort_index") thread_order[{pid, tid}] = e["args"]["sort_index"].integer();
    }
    std::map<std::string, u32> procs;
    std::map<std::pair<std::string, std::string>, u32> threads;
    std::map<std::tuple<std::string, std::string>, u32> counters;
    auto proc = [&](const std::string& pid) {
        auto it = procs.find(pid);
        if (it != procs.end()) return it->second;
        const auto n = proc_names.find(pid);
        const std::string name = (n != proc_names.end() && !n->second.empty() ? n->second : "Process") + " " + pid;
        return procs[pid] = out->track(name, -1, TraceKind::kGroup, static_cast<u32>(procs.size()));
    };
    auto thread = [&](const std::string& pid, const std::string& tid) {
        auto it = threads.find({pid, tid});
        if (it != threads.end()) return it->second;
        const u32 p = proc(pid);
        const auto n = thread_names.find({pid, tid});
        const auto o = thread_order.find({pid, tid});
        const std::string name = n != thread_names.end() && !n->second.empty() ? n->second : "Thread " + tid;
        return threads[{pid, tid}] = out->track(name, static_cast<i32>(p), TraceKind::kThread, o != thread_order.end() ? static_cast<u32>(o->second) : static_cast<u32>(threads.size()));
    };

    struct Open {
        u64 t;
        std::string name, args;
    };
    std::map<u32, std::vector<Open>> stacks;
    struct Pending {
        u32 track;
        u64 t0, t1;
        std::string name, args;
        u64 corr = 0;
    };
    std::vector<Pending> spans;
    struct FlowAt {
        u32 track;
        u64 t;
        u64 id;
    };
    std::vector<FlowAt> flows;
    std::map<std::string, u64> flow_ids;
    auto args_of = [](json::Value e) {
        const json::Value a = e["args"];
        if (!a.is_object() || !a.size()) return std::string();
        std::string s;
        json::dump(s, a);
        if (s.size() > 400) s = s.substr(0, 400) + "\xE2\x80\xA6";
        return s;
    };
    u64 n = 0;
    for (const json::Value e : events) {
        const std::string_view ph = e["ph"].str();
        if (ph.empty() || ph == "M") continue;
        ++n;
        const std::string pid = id_text(e["pid"]), tid = id_text(e["tid"]);
        const u64 t = ns_of(e["ts"].number());
        const std::string name(e["name"].str());
        if (ph == "X") {
            const u32 tr = thread(pid, tid);
            spans.push_back({tr, t, t + ns_of(e["dur"].number()), name, args_of(e)});
        } else if (ph == "B") {
            stacks[thread(pid, tid)].push_back({t, name, args_of(e)});
        } else if (ph == "E") {
            const u32 tr = thread(pid, tid);
            auto& st = stacks[tr];
            if (st.empty()) continue;
            Open o = std::move(st.back());
            st.pop_back();
            std::string a = args_of(e);
            spans.push_back({tr, o.t, t, o.name, a.empty() ? o.args : o.args.empty() ? a : o.args + " " + a});
        } else if (ph == "i" || ph == "I" || ph == "n" || ph == "R") {
            const std::string_view scope = e["s"].str();
            out->instant(scope == "p" || scope == "g" ? proc(pid) : thread(pid, tid), t, name);
        } else if (ph == "C") {
            const json::Value a = e["args"];
            for (const json::Value m : a) {
                const std::string key = a.size() == 1 ? name : name + "." + std::string(m.key());
                auto it = counters.find({pid, key});
                if (it == counters.end()) it = counters.emplace(std::tuple{pid, key}, out->track(key, static_cast<i32>(proc(pid)), TraceKind::kCounter, 1000000 + static_cast<u32>(counters.size()))).first;
                out->counter(it->second, t, m.number(m.is_string() ? std::atof(std::string(m.str()).c_str()) : 0));
            }
        } else if (ph == "s" || ph == "t" || ph == "f") {
            const std::string key = id_text(e["id"]) + "/" + std::string(e["cat"].str()) + "/" + std::string(e["id2"]["global"].str());
            const auto [it, fresh] = flow_ids.try_emplace(key, flow_ids.size() + 1);
            flows.push_back({thread(pid, tid), t, it->second});
        }
    }
    // A flow's ends: the deepest span of its thread that holds its time.
    std::map<u32, std::vector<size_t>> by_track;  // (each track's spans)
    if (!flows.empty())
        for (size_t i = 0; i < spans.size(); ++i) by_track[spans[i].track].push_back(i);
    for (const FlowAt& f : flows) {
        Pending* best = nullptr;
        for (const size_t i : by_track[f.track])
            if (Pending& s = spans[i]; s.t0 <= f.t && f.t <= s.t1 && (!best || s.t1 - s.t0 < best->t1 - best->t0)) best = &s;
        if (best && !best->corr) best->corr = (1ull << 62) | f.id;
    }
    for (Pending& s : spans) out->span(s.track, s.t0, s.t1, s.name, s.corr, std::move(s.args));
    about->spans = spans.size();
    out->finish();
    if (!n) return *why = "no events in it", false;
    return true;
}


}  // namespace blit

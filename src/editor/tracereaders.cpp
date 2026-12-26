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

// A span as VizTracer names it, "Session.load (/p/app.py:12)": its function,
// and its place (none for a built-in's, "list.append", or a frozen module's).
bool viztracer_name(std::string* name, std::string* place) {
    if (!name->ends_with(')')) return false;
    const size_t open = name->find(" ("), colon = name->rfind(':');
    if (open == std::string::npos || colon == std::string::npos || colon < open + 2) return false;
    for (size_t i = colon + 1; i + 1 < name->size(); ++i)
        if ((*name)[i] < '0' || (*name)[i] > '9') return false;
    if (colon + 2 == name->size()) return false;
    if ((*name)[open + 2] != '<') *place = name->substr(open + 2, name->size() - open - 3);
    name->resize(open);
    return true;
}

}  // namespace

bool looks_like_chrome_trace(std::string_view text) {
    const size_t at = text.find_first_not_of(" \t\r\n");
    if (at == std::string_view::npos) return false;
    if (text[at] == '{') return text.find("\"traceEvents\"") != std::string_view::npos;
    return text[at] == '[' && text.substr(0, 4096).find("\"ph\"") != std::string_view::npos;
}

bool read_chrome_trace(std::string_view text, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop) { return read_chrome_trace(std::string(text), out, about, why, stop); }

bool read_chrome_trace(std::string&& text, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop) {
    json::Doc doc;
    if (!doc.parse(std::move(text), stop)) return *why = stop.stop_requested() ? "Stopped" : "not JSON", false;
    json::Value events = doc.root();
    if (events.is_object()) events = events["traceEvents"];
    if (!events.is_array()) return *why = "no traceEvents in it", false;
    about->kind = "Chrome trace JSON";
    const json::Value viz = doc.root().is_object() ? doc.root()["viztracer_metadata"] : json::Value();  // (a Python program's calls, by VizTracer)
    if (viz.exists()) {
        about->no_source = "a function of Python's own, written in C";
        about->kind = "VizTracer" + (viz["version"].str().empty() ? std::string() : " " + std::string(viz["version"].str()));
        if (viz["overflow"].boolean()) about->kind += ", its last calls only (its buffer was full)";
    }

    // Names first (M events may come anywhere).
    std::map<std::string, std::string> proc_names;
    std::map<std::pair<std::string, std::string>, std::string> thread_names;
    std::map<std::pair<std::string, std::string>, i64> thread_order;
    u64 seen = 0;  // (asked to stop: looked at every so many)
    for (const json::Value e : events) {
        if (++seen % 1024 == 0 && stop.stop_requested()) return *why = "Stopped", false;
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

    std::map<std::pair<std::string, std::string>, u32> asyncs;
    auto async_track = [&](const std::string& pid, const std::string& cat) {
        auto it = asyncs.find({pid, cat});
        if (it != asyncs.end()) return it->second;
        return asyncs[{pid, cat}] = out->track(cat.empty() ? "Async" : cat + " (async)", static_cast<i32>(proc(pid)), TraceKind::kThread, 500000 + static_cast<u32>(asyncs.size()));
    };

    struct Open {
        u64 t;
        std::string name, args;
        u32 cat = 0, place = 0;
    };
    std::map<u32, std::vector<Open>> stacks;
    std::map<std::tuple<std::string, std::string, std::string>, std::vector<Open>> async_open;  // (async spans begun, by process, category and id)
    // (A span's fields are kept as the index's detail, once for the same
    // text: a big trace's spans say the same thing many times.)
    struct Pending {
        u32 track;
        u64 t0, t1;
        std::string name;
        u32 args = 0;
        u64 corr = 0;
        u32 cat = 0, place = 0;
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
    // Where it was said to be from, as Chromium (src_file), Perfetto
    // (file_name) and others name it in its args.
    auto place_of = [&](json::Value e) -> u32 {
        const json::Value a = e["args"];
        if (!a.is_object()) return 0;
        for (const auto& [file, line] : {std::pair{"src_file", "src_line"}, {"file_name", "line_number"}, {"file", "line"}})
            if (const std::string_view f = a[file].str(); !f.empty()) return out->name(std::string(f) + ":" + std::to_string(std::max<i64>(1, a[line].integer())));
        return 0;
    };
    auto cat_of = [&](json::Value e) { return out->name(e["cat"].str()); };
    // PyTorch's profiler: a GPU's kernels and copies by their categories, and
    // "[memory]", an instant for each block its allocator hands out (Bytes
    // over 0) or takes back.
    GpuUse& use = *about->use;
    const u32 kernels = out->name("kernel"), copies = out->name("gpu_memcpy");
    auto device_of = [&](const json::Value a, const std::string& pid) { return use.device("GPU " + (a["device"].exists() ? id_text(a["device"]) : pid)); };
    auto stream_of = [](const json::Value a) { return a["stream"].exists() ? a["stream"].integer() : -1; };
    std::vector<size_t> copied;  // (the span of each of use.copies)
    u64 n = 0, last = 0;  // (last: the latest time in it)
    for (const json::Value e : events) {
        const std::string_view ph = e["ph"].str();
        if (ph.empty() || ph == "M") continue;
        if (++n % 1024 == 0 && stop.stop_requested()) return *why = "Stopped", false;
        const std::string pid = id_text(e["pid"]), tid = id_text(e["tid"]);
        const u64 t = ns_of(e["ts"].number());
        last = std::max(last, ph == "X" ? t + ns_of(e["dur"].number()) : t);
        const std::string name(e["name"].str());
        if (ph == "X") {
            const u32 tr = thread(pid, tid);
            spans.push_back({tr, t, t + ns_of(e["dur"].number()), name, out->detail(args_of(e)), 0, cat_of(e), place_of(e)});
            if (const u32 cat = spans.back().cat; cat && (cat == kernels || cat == copies)) {
                const json::Value a = e["args"];
                if (cat == kernels) use.queue(tr, device_of(a, pid), kernels, stream_of(a));
                else if (GpuUse::Way way; GpuUse::way_of(name, &way)) copied.push_back(spans.size() - 1), use.copies.push_back({t, spans.back().t1, static_cast<u64>(std::max<i64>(0, a["bytes"].integer())), 0, device_of(a, pid), tr, way, name.find("Pageable") != std::string::npos, stream_of(a)});
            }
            if (std::string at; viz.exists() && viztracer_name(&spans.back().name, &at) && !at.empty()) spans.back().place = out->name(at);
        } else if (ph == "B") {
            stacks[thread(pid, tid)].push_back({t, name, args_of(e), cat_of(e), place_of(e)});
        } else if (ph == "E") {
            const u32 tr = thread(pid, tid);
            auto& st = stacks[tr];
            if (st.empty()) {
                ++about->skipped;  // (an end with no begin)
                continue;
            }
            Open o = std::move(st.back());
            st.pop_back();
            std::string a = args_of(e);
            spans.push_back({tr, o.t, t, o.name, out->detail(a.empty() ? o.args : o.args.empty() ? a : o.args + " " + a), 0, o.cat, o.place});
        } else if (ph == "b" || ph == "e" || ph == "S" || ph == "F" || (ph == "n" && (e["id"].exists() || e["id2"].exists()))) {
            // Async spans (nestable b/e, and the older S/F): overlapping
            // work, a request's or a copy's, on a track of their own for
            // each category in the process, matched by their id; the rows
            // of the track are laid out as a thread's are (one that overlaps
            // another goes below it).
            const std::string cat(e["cat"].str());
            const std::string id = id_text(e["id"]) + "/" + id_text(e["id2"]["local"]) + "/" + id_text(e["id2"]["global"]);
            const u32 tr = async_track(pid, cat);
            if (ph == "n") {
                out->instant(tr, t, name);
                continue;
            }
            // (S/F are matched by their name too; b/e by their id, the
            // innermost of the same name, else the innermost.)
            auto& st = async_open[{pid, cat, id + (ph == "S" || ph == "F" ? "/" + name : std::string())}];
            if (ph == "b" || ph == "S") {
                st.push_back({t, name, args_of(e), cat_of(e), place_of(e)});
                continue;
            }
            if (st.empty()) {
                ++about->skipped;  // (an end with no begin)
                continue;
            }
            size_t k = st.size() - 1;
            for (size_t j = st.size(); j-- > 0;)
                if (st[j].name == name) {
                    k = j;
                    break;
                }
            Open o = std::move(st[k]);
            st.erase(st.begin() + static_cast<std::ptrdiff_t>(k));
            const std::string a = args_of(e);
            spans.push_back({tr, o.t, t, o.name, out->detail(a.empty() ? o.args : o.args.empty() ? a : o.args + " " + a), 0, o.cat, o.place});
        } else if (ph == "T" || ph == "p") {  // (an older async span's steps: marks on its track)
            out->instant(async_track(pid, std::string(e["cat"].str())), t, name);
        } else if (ph == "i" || ph == "I" || ph == "n" || ph == "R") {
            const std::string_view scope = e["s"].str();
            out->instant(scope == "p" || scope == "g" ? proc(pid) : thread(pid, tid), t, name);
            if (const json::Value a = e["args"]; name == "[memory]" && a["Bytes"].exists() && a["Addr"].exists()) {
                const i64 bytes = a["Bytes"].integer(), id = a["Device Id"].integer();
                const bool host = a["Device Type"].integer() == 0;
                const u32 of = proc(pid), pool = use.pool(out->tracks()[of].name, host ? "Host" : "GPU " + std::to_string(id), "", static_cast<i32>(of), 900000 + static_cast<u32>(id + 1));
                use.events.push_back({t, static_cast<u64>(a["Addr"].integer()), static_cast<u64>(bytes < 0 ? -bytes : bytes), 0, pool, static_cast<i32>(thread(pid, tid)), 0, bytes < 0, -1});
            }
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
        } else {
            ++about->skipped;  // (objects' snapshots, samples, memory dumps: not shown)
        }
    }
    for (const auto& [key, st] : async_open) about->skipped += st.size();  // (begun, never ended)
    // (Calls begun and never ended, a program's that hung or was killed: to the trace's end.)
    for (auto& [tr, st] : stacks)
        for (Open& o : st) spans.push_back({tr, o.t, std::max(o.t, last), std::move(o.name), out->detail(o.args + (o.args.empty() ? "" : " \xC2\xB7 ") + kNeverEnded), 0, o.cat, o.place});
    // A flow's ends: the deepest span of its thread that holds its time.
    // (Each track's spans by start, outer before inner, each knowing the
    // span it is in: a flow's is found by a binary search to the last span
    // that starts by its time, then up through those it is in until one
    // holds it. A PyTorch trace has a flow for most of its spans.)
    std::map<u32, std::vector<size_t>> by_track;  // (each track's spans)
    std::vector<i64> outer;                       // (by span: the span it is in, -1 none)
    if (!flows.empty()) {
        for (size_t i = 0; i < spans.size(); ++i) by_track[spans[i].track].push_back(i);
        outer.assign(spans.size(), -1);
        for (auto& [tr, list] : by_track) {
            std::ranges::sort(list, [&](size_t a, size_t b) { return spans[a].t0 != spans[b].t0 ? spans[a].t0 < spans[b].t0 : spans[a].t1 > spans[b].t1; });
            std::vector<size_t> in;  // (the spans that hold this one's start)
            for (const size_t i : list) {
                while (!in.empty() && !(spans[in.back()].t0 <= spans[i].t0 && spans[i].t1 <= spans[in.back()].t1)) in.pop_back();
                outer[i] = in.empty() ? -1 : static_cast<i64>(in.back());
                in.push_back(i);
            }
        }
    }
    for (const FlowAt& f : flows) {
        const auto it = by_track.find(f.track);
        if (it == by_track.end()) continue;
        const std::vector<size_t>& list = it->second;
        const auto past = std::ranges::upper_bound(list, f.t, {}, [&](size_t i) { return spans[i].t0; });
        if (past == list.begin()) continue;
        i64 at = static_cast<i64>(*(past - 1));
        while (at >= 0 && spans[static_cast<size_t>(at)].t1 < f.t) at = outer[static_cast<size_t>(at)];
        if (at >= 0 && !spans[static_cast<size_t>(at)].corr) spans[static_cast<size_t>(at)].corr = (1ull << 62) | f.id;
    }
    for (size_t i = 0; i < copied.size(); ++i) use.copies[i].corr = spans[copied[i]].corr;
    for (Pending& s : spans) {
        out->span_with(s.track, s.t0, s.t1, s.name, s.corr, s.args);
        out->span_of(out->name_of(s.cat), out->name_of(s.place));
    }
    about->spans = spans.size();
    use.settle(out);
    if (!out->finish(stop)) return *why = "Stopped", false;
    if (!n) return *why = "no events in it", false;
    return true;
}


}  // namespace blit

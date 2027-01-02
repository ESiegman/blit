#include "profile.hpp"
#include "addrsrc.hpp"
#include "entities.hpp"
#include "escapes.hpp"
#include "fnv.hpp"
#include "strutil.hpp"
#include "shell.hpp"
#include "compat.hpp"  // (BLIT_HAS_EMBED)

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>

#include "amount.hpp"
#include "json.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "threadstart.hpp"
#include "windowshost.hpp"
#include "process.hpp"

extern char** environ;

namespace blit {

// ---------------------------------------------------------------- the profile

namespace {

std::string_view base_name(std::string_view path) { return path_base(path); }

}  // namespace

void Profile::add(std::span<const Frame> frames, u64 w, u64 thread, std::string_view thread_name, double time, int cpu) {
    if (nodes.empty()) {
        nodes.push_back({});
        funcs.push_back({std::string(base_name(program)), program, {}, 0, 0, 0, true});  // [0]: the program, all of it
    }
    if (w == 0) w = 1;
    ++samples;
    ++sample_no_;
    weight += w;
    nodes[0].total += w;
    funcs[0].total += w;
    const u32 leaf = add_path(0, frames, w, true);
    // And in its thread's own tree, under a root of its own.
    auto [it, fresh] = thread_ids_.try_emplace(thread, static_cast<u32>(by_thread.size()));
    if (fresh) {
        nodes.push_back({0, 0, 0, 0, {}});
        by_thread.push_back({thread_name.empty() ? "Thread " + std::to_string(thread) : std::string(thread_name), thread, 0, 0, static_cast<u32>(nodes.size() - 1)});
    }
    ProfileThread& t = by_thread[it->second];
    // A thread that names itself once it is going (pthread_setname_np) is
    // called by its program's name in perf's first samples of it: the name
    // it has last is its name.
    if (!fresh && !thread_name.empty() && t.name != thread_name) t.name = thread_name;
    t.weight += w;
    ++t.samples;
    nodes[t.root].total += w;
    const u32 thread_leaf = add_path(t.root, frames, w, false);
    if (time >= 0) timeline.push_back({time, leaf, thread_leaf, thread, w});
    if (cpu >= 0) cpus[thread][static_cast<u32>(cpu)] += w;
}

// A sample's frames into the tree under `root` (counts: and into the
// functions' weights and the lines', which are the whole profile's).
u32 Profile::add_path(u32 root, std::span<const Frame> frames, u64 w, bool counts) {
    std::vector<std::pair<std::string_view, u32>> lines_now;  // (each line counted once in a sample)
    u32 node = root;
    for (size_t k = frames.size(); k-- > 0;) {  // from the outermost in
        const Frame& f = frames[k];
        std::string key;
        key.reserve(f.name.size() + f.module.size() + 1);
        key.append(f.name).push_back('\0');
        key.append(f.module);
        auto [fi, fresh_func] = func_ids_.try_emplace(std::move(key), static_cast<u32>(funcs.size()));
        const u32 fid = fi->second;
        if (fresh_func) funcs.push_back({std::string(f.name), std::string(f.module), {}, 0, 0, 0, false});
        if (counts && f.addr != ~0ull) insns[fid][f.addr] += w;
        if (counts) {
            ProfileFunc& func = funcs[fid];
            if (seen_.size() <= fid) seen_.resize(fid + 1, 0);
            if (seen_[fid] != sample_no_) {
                seen_[fid] = sample_no_;
                func.total += w;
            }
            if (!f.file.empty() && f.line) {
                if (func.file.empty()) func.file = f.file;
                if (func.file == f.file && (func.line == 0 || f.line < func.line)) func.line = f.line;
                const std::pair<std::string_view, u32> here{f.file, f.line};
                if (std::ranges::find(lines_now, here) == lines_now.end()) {
                    lines_now.push_back(here);
                    lines[std::string(f.file)][f.line].total += w;
                }
            }
        }
        auto [ni, fresh_node] = node_ids_.try_emplace(static_cast<u64>(node) << 32 | fid, static_cast<u32>(nodes.size()));
        if (fresh_node) {
            nodes.push_back({fid, node, 0, 0, {}});
            nodes[node].kids.push_back(ni->second);
        }
        node = ni->second;
        nodes[node].total += w;
    }
    nodes[node].self += w;
    if (frames.empty() || !counts) return node;
    funcs[nodes[node].func].self += w;
    const Frame& leaf = frames.front();
    if (!leaf.file.empty() && leaf.line) lines[std::string(leaf.file)][leaf.line].self += w;
    return node;
}

Profile narrow_profile(const Profile& p, double t0, double t1) {
    Profile q = p;
    q.weight = q.samples = 0;
    q.seconds = std::max(0.0, t1 - t0);
    for (ProfileNode& n : q.nodes) n.total = n.self = 0;
    for (ProfileFunc& f : q.funcs) f.self = f.total = 0;
    for (ProfileThread& t : q.by_thread) t.weight = t.samples = 0;
    std::unordered_map<u64, size_t> thread_of;
    for (size_t i = 0; i < q.by_thread.size(); ++i) thread_of.emplace(q.by_thread[i].id, i);
    std::vector<u64> seen(q.funcs.size(), ~0ull);
    for (size_t k = 0; k < p.timeline.size(); ++k) {
        const Profile::Sample& s = p.timeline[k];
        if (s.t < t0 || s.t > t1) continue;
        q.weight += s.w;
        ++q.samples;
        if (s.leaf < q.nodes.size()) {  // the whole tree, and the functions' weights (each once a sample)
            q.nodes[s.leaf].self += s.w;
            q.funcs[q.nodes[s.leaf].func].self += s.w;
            for (u32 n = s.leaf;; n = q.nodes[n].parent) {
                q.nodes[n].total += s.w;
                if (seen[q.nodes[n].func] != k) seen[q.nodes[n].func] = k, q.funcs[q.nodes[n].func].total += s.w;
                if (n == 0) break;
            }
        }
        if (const auto it = thread_of.find(s.thread); it != thread_of.end() && s.thread_leaf < q.nodes.size()) {  // its thread's tree
            ProfileThread& t = q.by_thread[it->second];
            t.weight += s.w;
            ++t.samples;
            q.nodes[s.thread_leaf].self += s.w;
            for (u32 n = s.thread_leaf;; n = q.nodes[n].parent) {
                q.nodes[n].total += s.w;
                if (n == t.root) break;
            }
        }
    }
    for (ProfileNode& node : q.nodes)
        std::ranges::stable_sort(node.kids, [&](u32 a, u32 b) { return q.nodes[a].total > q.nodes[b].total; });
    return q;
}

namespace {

// Another tree of a profile's: the same functions, threads and lines, its
// nodes made again under a root for all threads and one for each.
struct Regrown {
    Profile q;
    std::vector<bool> is_root;  // (of the profile's nodes)
    std::vector<u32> root_of;   // (an original root -> its root here)

    explicit Regrown(const Profile& p) : is_root(p.nodes.size(), false), root_of(p.nodes.size(), 0) {
        q.program = p.program, q.args = p.args, q.backend = p.backend, q.host = p.host, q.when = p.when;
        q.weight = p.weight, q.samples = p.samples, q.seconds = p.seconds, q.threads = p.threads;
        q.unit = p.unit, q.kind = p.kind, q.funcs = p.funcs, q.lines = p.lines, q.output = p.output, q.note = p.note;
        q.insns = p.insns, q.insn_base = p.insn_base, q.cpus = p.cpus;
        if (p.nodes.empty()) return;
        q.nodes.push_back({p.nodes[0].func, 0, p.nodes[0].total, 0, {}});
        is_root[0] = true;
        for (const ProfileThread& t : p.by_thread) {
            is_root[t.root] = true;
            root_of[t.root] = static_cast<u32>(q.nodes.size());
            q.nodes.push_back({p.nodes[t.root].func, 0, p.nodes[t.root].total, 0, {}});
            ProfileThread nt = t;
            nt.root = root_of[t.root];
            q.by_thread.push_back(nt);
        }
    }
    u32 child(u32 parent, u32 func) {
        const u64 key = static_cast<u64>(parent) << 32 | func;
        if (const auto it = ids_.find(key); it != ids_.end()) return it->second;
        const u32 id = static_cast<u32>(q.nodes.size());
        q.nodes.push_back({func, parent, 0, 0, {}});
        q.nodes[parent].kids.push_back(id);
        ids_.emplace(key, id);
        return id;
    }
    Profile done() {  // (the kids in order)
        for (ProfileNode& node : q.nodes)
            std::ranges::sort(node.kids, [&](u32 a, u32 b) { return q.nodes[a].total != q.nodes[b].total ? q.nodes[a].total > q.nodes[b].total : q.funcs[q.nodes[a].func].name < q.funcs[q.nodes[b].func].name; });
        return std::move(q);
    }

private:
    std::unordered_map<u64, u32> ids_;  // parent << 32 | func
};

}  // namespace

Profile invert_profile(const Profile& p) {
    Regrown g(p);
    for (u32 n = 1; n < p.nodes.size(); ++n) {
        if (g.is_root[n] || p.nodes[n].self == 0) continue;
        const u64 w = p.nodes[n].self;
        u32 r = n;  // (the root it is under)
        while (!g.is_root[r]) r = p.nodes[r].parent;
        u32 at = g.root_of[r];
        bool first = true;
        for (u32 m = n; !g.is_root[m]; m = p.nodes[m].parent) {
            at = g.child(at, p.nodes[m].func);
            g.q.nodes[at].total += w;
            if (first) g.q.nodes[at].self += w;  // (its own time: where it was spent)
            first = false;
        }
    }
    return g.done();
}

Profile focus_profile(const Profile& p, u32 func) {
    Regrown g(p);
    for (ProfileNode& root : g.q.nodes) root.total = 0;
    // Each node's place in the new tree (kNone: not under the function), its
    // parent's found before it: a node comes after its parent.
    constexpr u32 kNone = ~0u;
    std::vector<u32> at(p.nodes.size(), kNone), root(p.nodes.size(), 0);
    for (u32 n = 0; n < p.nodes.size(); ++n) {
        const ProfileNode& node = p.nodes[n];
        if (g.is_root[n]) {
            root[n] = g.root_of[n];
            continue;
        }
        root[n] = root[node.parent];
        const u32 above = at[node.parent];
        if (!node.total || (above == kNone && node.func != func)) continue;  // (none: left out of a stretch)
        at[n] = g.child(above == kNone ? root[n] : above, node.func);
        g.q.nodes[at[n]].total += node.total;
        g.q.nodes[at[n]].self += node.self;
        if (above == kNone) g.q.nodes[root[n]].total += node.total;
    }
    return g.done();
}

ProfileDiff diff_profiles(const Profile& before, const Profile& after, bool by_share) {
    ProfileDiff d;
    d.comparable = before.unit == after.unit && before.weight && after.weight;
    d.by_share = by_share || !d.comparable;
    d.weight_before = before.weight, d.weight_after = after.weight, d.unit = after.unit;
    d.node_before.assign(after.nodes.size(), -1.0);
    if (after.nodes.empty() || before.nodes.empty()) return d;
    const double aw = after.weight ? static_cast<double>(after.weight) : 1.0;
    const double bw = d.by_share ? (before.weight ? static_cast<double>(before.weight) : 1.0) : aw;  // (by what each spent: the earlier's in the later's terms)
    auto key = [](const ProfileFunc& f) { return f.name + '\0' + f.module; };
    // The same paths: from the roots down, each kid matched by its function.
    d.node_before[0] = static_cast<double>(before.nodes[0].total) / bw;
    std::vector<std::pair<u32, u32>> todo{{0, 0}};
    while (!todo.empty()) {
        const auto [a, b] = todo.back();
        todo.pop_back();
        for (const u32 ka : after.nodes[a].kids) {
            const std::string want = key(after.funcs[after.nodes[ka].func]);
            for (const u32 kb : before.nodes[b].kids)
                if (key(before.funcs[before.nodes[kb].func]) == want) {
                    d.node_before[ka] = static_cast<double>(before.nodes[kb].total) / bw;
                    todo.emplace_back(ka, kb);
                    break;
                }
        }
    }
    // The functions, by their names.
    std::unordered_map<std::string, u32> was;
    for (u32 f = 1; f < before.funcs.size(); ++f) was.emplace(key(before.funcs[f]), f);
    std::vector<bool> seen(before.funcs.size(), false);
    for (u32 f = 1; f < after.funcs.size(); ++f) {
        const ProfileFunc& af = after.funcs[f];
        if (!af.total) continue;
        ProfileDiff::Row r;
        r.func = f;
        r.name = af.name;
        r.self_after = static_cast<double>(af.self) / aw, r.total_after = static_cast<double>(af.total) / aw;
        if (const auto it = was.find(key(af)); it != was.end()) {
            seen[it->second] = true;
            r.self_before = static_cast<double>(before.funcs[it->second].self) / bw, r.total_before = static_cast<double>(before.funcs[it->second].total) / bw;
        }
        d.rows.push_back(std::move(r));
    }
    for (u32 f = 1; f < before.funcs.size(); ++f)
        if (!seen[f] && before.funcs[f].total) {
            ProfileDiff::Row r;
            r.name = before.funcs[f].name;
            r.self_before = static_cast<double>(before.funcs[f].self) / bw, r.total_before = static_cast<double>(before.funcs[f].total) / bw;
            d.rows.push_back(std::move(r));
        }
    std::ranges::stable_sort(d.rows, [](const ProfileDiff::Row& x, const ProfileDiff::Row& y) {
        const double dx = std::abs(x.self_after - x.self_before), dy = std::abs(y.self_after - y.self_before);
        return dx != dy ? dx > dy : std::abs(x.total_after - x.total_before) > std::abs(y.total_after - y.total_before);
    });
    return d;
}

bool Profile::thread_root(u32 node) const {
    return node != 0 && std::ranges::any_of(by_thread, [&](const ProfileThread& t) { return t.root == node; });
}

void Profile::weights_under(u32 root, std::vector<u64>* self, std::vector<u64>* total) const {
    self->assign(funcs.size(), 0);
    total->assign(funcs.size(), 0);
    if (root >= nodes.size()) return;
    // Depth first, each function's total counted at the outermost of it on a path (a recursion is not counted twice).
    std::vector<u32> on_path(funcs.size(), 0);
    std::vector<std::pair<u32, bool>> todo{{root, false}};  // (node, leaving it)
    while (!todo.empty()) {
        const auto [n, leaving] = todo.back();
        todo.pop_back();
        const ProfileNode& node = nodes[n];
        if (leaving) {
            --on_path[node.func];
            continue;
        }
        (*self)[node.func] += node.self;
        if (on_path[node.func]++ == 0) (*total)[node.func] += node.total;
        todo.push_back({n, true});
        for (const u32 k : node.kids) todo.push_back({k, false});
    }
}

void Profile::finish() {
    if (nodes.empty()) {
        nodes.push_back({});
        funcs.push_back({std::string(base_name(program)), program, {}, 0, 0, 0, true});
    }
    for (ProfileNode& n : nodes)
        std::ranges::sort(n.kids, [&](u32 a, u32 b) { return nodes[a].total != nodes[b].total ? nodes[a].total > nodes[b].total : funcs[nodes[a].func].name < funcs[nodes[b].func].name; });
    const std::string_view prog = base_name(program);
    bool any_own = own_said;
    for (size_t i = 1; i < funcs.size() && !own_said; ++i) any_own |= funcs[i].own = !prog.empty() && base_name(funcs[i].module) == prog;
    // (Read from a file, perf.data or a perf script's text, "program" is the
    // file's name: then the program is the module main() is in.)
    if (!any_own) {
        const auto main_fn = std::ranges::find_if(funcs, [](const ProfileFunc& f) { return f.name == "main" && !f.module.empty(); });
        if (main_fn != funcs.end()) {
            const std::string_view module = base_name(main_fn->module);
            for (size_t i = 1; i < funcs.size(); ++i) funcs[i].own = base_name(funcs[i].module) == module;
        }
    }
    std::ranges::stable_sort(by_thread, [](const ProfileThread& a, const ProfileThread& b) { return a.weight > b.weight; });
    threads = std::max<u32>(threads, static_cast<u32>(by_thread.size()));
    if (!timeline.empty()) {  // (times from the first sample)
        double t0 = timeline[0].t;
        for (const Sample& s : timeline) t0 = std::min(t0, s.t);
        for (Sample& s : timeline) s.t -= t0;
    }
    func_ids_.clear();
    node_ids_.clear();
    thread_ids_.clear();
    seen_.clear();
}

// ---------------------------------------------------------------- as a file

// JSON: what was run and how, then the functions, the nodes (a node's
// parent; -1 for a root, which is no node's kid), the threads, the lines.
std::string Profile::to_json() const {
    std::string o = "{\"blit_profile\":1";
    auto field = [&](const char* k, std::string_view v) {
        o += ",\"";
        o += k;
        o += "\":";
        json::quote(o, v);
    };
    auto num = [&](const char* k, double v) { o += std::format(",\"{}\":{}", k, v); };
    field("program", program), field("args", args), field("backend", backend), field("host", host), field("when", when);
    field("unit", unit), field("output", output), field("note", note), field("kind", kind);
    num("weight", static_cast<double>(weight)), num("samples", static_cast<double>(samples)), num("seconds", seconds), num("threads", threads);
    o += ",\"funcs\":[";
    for (size_t i = 0; i < funcs.size(); ++i) {
        const ProfileFunc& f = funcs[i];
        o += i ? ",[" : "[";
        json::quote(o, f.name), o += ",", json::quote(o, f.module), o += ",", json::quote(o, f.file);
        o += std::format(",{},{},{},{}]", f.line, f.self, f.total, f.own ? 1 : 0);
    }
    o += "],\"nodes\":[";
    for (size_t i = 0; i < nodes.size(); ++i) {
        const ProfileNode& n = nodes[i];
        const bool root = i == 0 || thread_root(static_cast<u32>(i));
        o += std::format("{}[{},{},{},{}]", i ? "," : "", n.func, root ? -1 : static_cast<i64>(n.parent), n.total, n.self);
    }
    o += "],\"by_thread\":[";
    for (size_t i = 0; i < by_thread.size(); ++i) {
        const ProfileThread& t = by_thread[i];
        o += i ? ",[" : "[";
        json::quote(o, t.name);
        o += std::format(",{},{},{},{}]", t.id, t.weight, t.samples, t.root);
    }
    o += "],\"timeline\":[";
    for (size_t i = 0; i < timeline.size(); ++i) {
        const Sample& s = timeline[i];
        o += std::format("{}[{},{},{},{},{}]", i ? "," : "", s.t, s.leaf, s.thread_leaf, s.thread, s.w);
    }
    o += "],\"heap\":[";
    for (size_t i = 0; i < heap.size(); ++i) o += std::format("{}[{},{}]", i ? "," : "", heap[i].t, heap[i].bytes);
    o += "]";
    field("heap_unit", heap_unit);
    field("insn_base", insn_base);
    o += ",\"insns\":{";
    for (bool one = true; const auto& [f, by] : insns) {
        o += std::format("{}\"{}\":[", one ? "" : ",", f);
        one = false;
        for (bool o1 = true; const auto& [a, w] : by) o += std::format("{}[{},{}]", o1 ? "" : ",", a, w), o1 = false;
        o += "]";
    }
    o += "}";
    o += ",\"cpus\":{";
    for (bool one = true; const auto& [t, by] : cpus) {
        o += std::format("{}\"{}\":[", one ? "" : ",", t);
        one = false;
        for (bool o1 = true; const auto& [c, w] : by) o += std::format("{}[{},{}]", o1 ? "" : ",", c, w), o1 = false;
        o += "]";
    }
    o += "}";
    o += ",\"lines\":{";
    bool first = true;
    for (const auto& [file, by_line] : lines) {
        if (!first) o += ",";
        first = false;
        json::quote(o, file);
        o += ":[";
        bool one = true;
        for (const auto& [line, w] : by_line) {
            o += std::format("{}[{},{},{}", one ? "" : ",", line, w.self, w.total);
            o += w.whole ? std::format(",{},{}]", w.hits, w.whole) : w.hits ? std::format(",{}]", w.hits) : std::string("]");
            one = false;
        }
        o += "]";
    }
    return o + "}}";
}

bool Profile::from_json(std::string_view text, Profile* out, std::string* err) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || doc.root()["blit_profile"].integer() != 1) {
        if (err) *err = "not a profile blit saved";
        return false;
    }
    const json::Value r = doc.root();
    Profile p;
    p.program = r["program"].str(), p.args = r["args"].str(), p.backend = r["backend"].str(), p.host = r["host"].str(), p.when = r["when"].str();
    p.unit = r["unit"].str(), p.output = r["output"].str(), p.note = r["note"].str();
    p.kind = r["kind"].str().empty() ? "time" : r["kind"].str();
    p.weight = static_cast<u64>(r["weight"].integer()), p.samples = static_cast<u64>(r["samples"].integer());
    p.own_said = true, p.seconds = r["seconds"].number(), p.threads = static_cast<u32>(r["threads"].integer());
    for (json::Value f : r["funcs"])
        p.funcs.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), std::string(f.at(2).str()), static_cast<u32>(f.at(3).integer()),
                           static_cast<u64>(f.at(4).integer()), static_cast<u64>(f.at(5).integer()), f.at(6).integer() != 0});
    for (json::Value n : r["nodes"]) {
        const i64 parent = n.at(1).integer(-1);
        const u32 func = static_cast<u32>(n.at(0).integer());
        if (func >= p.funcs.size() || parent >= static_cast<i64>(p.nodes.size())) {  // (a node comes after its parent)
            if (err) *err = "the profile's file is damaged";
            return false;
        }
        p.nodes.push_back({func, parent < 0 ? 0u : static_cast<u32>(parent), static_cast<u64>(n.at(2).integer()), static_cast<u64>(n.at(3).integer()), {}});
        if (parent >= 0) p.nodes[static_cast<size_t>(parent)].kids.push_back(static_cast<u32>(p.nodes.size() - 1));
    }
    for (json::Value t : r["by_thread"]) {
        const u32 root = static_cast<u32>(t.at(4).integer());
        if (root >= p.nodes.size()) continue;
        p.by_thread.push_back({std::string(t.at(0).str()), static_cast<u64>(t.at(1).integer()), static_cast<u64>(t.at(2).integer()), static_cast<u64>(t.at(3).integer()), root});
    }
    for (json::Value s : r["timeline"]) {
        const u32 leaf = static_cast<u32>(s.at(1).integer()), thread_leaf = static_cast<u32>(s.at(2).integer());
        if (leaf >= p.nodes.size() || thread_leaf >= p.nodes.size()) continue;
        p.timeline.push_back({s.at(0).number(), leaf, thread_leaf, static_cast<u64>(s.at(3).integer()), static_cast<u64>(s.at(4).integer())});
    }
    for (json::Value h : r["heap"]) p.heap.push_back({h.at(0).number(), static_cast<u64>(h.at(1).integer())});
    p.heap_unit = r["heap_unit"].str();
    p.insn_base = r["insn_base"].str();
    for (json::Value t : r["cpus"]) {
        const u64 tid = std::strtoull(std::string(t.key()).c_str(), nullptr, 10);
        for (json::Value c : t) p.cpus[tid][static_cast<u32>(c.at(0).integer())] += static_cast<u64>(c.at(1).integer());
    }
    for (json::Value f : r["insns"]) {
        const u32 fid = static_cast<u32>(std::strtoul(std::string(f.key()).c_str(), nullptr, 10));
        for (json::Value a : f) p.insns[fid][static_cast<u64>(a.at(0).number())] = static_cast<u64>(a.at(1).integer());
    }
    for (json::Value file : r["lines"])
        for (json::Value l : file) p.lines[std::string(file.key())][static_cast<u32>(l.at(0).integer())] = {static_cast<u64>(l.at(1).integer()), static_cast<u64>(l.at(2).integer()),
                                                                                    l.size() > 3 ? static_cast<u64>(l.at(3).integer()) : 0, l.size() > 4 ? static_cast<u64>(l.at(4).integer()) : 0};
    if (p.nodes.empty() || p.funcs.empty()) {
        if (err) *err = "the profile's file is damaged";
        return false;
    }
    for (ProfileNode& n : p.nodes)
        std::ranges::sort(n.kids, [&](u32 a, u32 b) { return p.nodes[a].total != p.nodes[b].total ? p.nodes[a].total > p.nodes[b].total : p.funcs[p.nodes[a].func].name < p.funcs[p.nodes[b].func].name; });
    *out = std::move(p);
    return true;
}

std::vector<u32> Profile::by_self() const {
    std::vector<u32> out;
    for (u32 i = 1; i < funcs.size(); ++i) out.push_back(i);
    std::ranges::sort(out, [&](u32 a, u32 b) { return funcs[a].self != funcs[b].self ? funcs[a].self > funcs[b].self : funcs[a].total > funcs[b].total; });
    return out;
}

// ---------------------------------------------------------------- perf

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// "file:line" (and " (inlined)" after it, or not): the file and line, or false.
bool split_srcline(std::string_view s, std::string_view* file, u32* line) {
    s = trim(s);
    if (s.ends_with(" (inlined)")) s.remove_suffix(10);
    const size_t colon = s.rfind(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= s.size()) return false;
    u32 n = 0;
    const auto [p, ec] = std::from_chars(s.data() + colon + 1, s.data() + s.size(), n);
    if (ec != std::errc() || p != s.data() + s.size() || n == 0) return false;
    *file = s.substr(0, colon);
    if (*file == "??") return false;
    *line = n;
    return true;
}

}  // namespace

// `perf script -F comm,tid,time,period,ip,sym,symoff,dso,srcline`: a line for each
// sample ("comm tid time: period"), then a line for each frame, the
// innermost first ("ip symbol+0xoff (dso)", no dso for an inlined one), each
// followed by its source line ("  file:line") when perf knows it, and a
// blank line.
std::string perf_line_key(std::string_view module, u64 offset) { return std::string(module) + "@" + std::to_string(offset); }

// A source line perf left as "name[offset]" (the module's base name, and
// the offset in it in hex), for the module named: its offset, or false.
static bool perf_module_offset(std::string_view t, std::string_view module, u64* off) {
    t = trim(t);
    if (!t.ends_with(']') || module.empty()) return false;
    const size_t open = t.rfind('[');
    if (open == std::string_view::npos || open == 0) return false;
    const std::string_view hex = t.substr(open + 1, t.size() - open - 2);
    return !hex.empty() && std::from_chars(hex.data(), hex.data() + hex.size(), *off, 16).ec == std::errc() && t.substr(0, open) == base_name(module);
}

// (Asked to stop: what was read so far is no profile.)
static bool reading_stopped(std::string* err) {
    if (err) *err = "Stopped";
    return false;
}

bool parse_perf_script(std::string_view text, const std::string& prefix, Profile* out, std::string* err, u64 scale, const std::unordered_map<std::string, std::string>* found,
                       std::stop_token stop) {
    struct F {
        std::string_view name, module, file;
        u32 line = 0;
        u64 addr = ~0ull;
        bool inlined = false;
    };
    std::vector<F> frames;
    std::deque<std::string> files;  // (prefixed paths, which the sample's frames point into: a deque does not move them)
    u64 period = 0, tid = 0;
    int cpu = -1;           // (the CPU it was taken on: "[003]", where perf recorded it)
    double when = -1;       // (the sample's time)
    std::string_view comm;  // (the sample's thread's name)
    bool in_sample = false, any_line = false;
    double first = -1, last = 0;
    std::vector<u64> tids;
    std::vector<Profile::Frame> pf;
    auto flush = [&] {
        if (!in_sample) return;
        in_sample = false;
        // An inlined frame is in the module of the frame it was inlined into (the next one out).
        for (size_t k = frames.size(); k-- > 0;)
            if (frames[k].module.empty() && k + 1 < frames.size()) frames[k].module = frames[k + 1].module;
        // One perf has no name for is named after where it is, and the
        // function with a name that called into it ("[libc.so.6] under
        // main"): a stripped library's start-up code and a hot leaf of it
        // that main calls are not one function. (Outermost first, so that a
        // run of them is named after the one function above them all.)
        std::string_view caller;
        for (size_t k = frames.size(); k-- > 0;) {
            F& f = frames[k];
            if (f.name != "[unknown]") {
                caller = f.name;
                continue;
            }
            if (f.module.empty()) continue;
            files.push_back("[" + std::string(base_name(f.module)) + "]" + (caller.empty() ? std::string() : " under " + std::string(caller)));
            f.name = files.back();
        }
        pf.clear();
        for (const F& f : frames) pf.push_back({f.name, f.module, f.file, f.line, f.addr});
        out->add(pf, period * scale, tid, comm, when, cpu);
        frames.clear();
        files.clear();
    };
    size_t at = 0;
    while (at <= text.size()) {
        if (stop.stop_requested()) return reading_stopped(err);
        const size_t nl = text.find('\n', at);
        const std::string_view line = text.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at);
        at = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        if (trim(line).empty()) {
            flush();
            continue;
        }
        if (line[0] != ' ' && line[0] != '\t') {  // a sample: "comm  tid  time:  period"
            flush();
            in_sample = true;
            period = 1;
            tid = 0;
            cpu = -1;
            when = -1;
            comm = {};
            std::string_view s = trim(line);
            const size_t sp = s.find_last_of(" \t");
            if (sp != std::string_view::npos) {
                u64 p = 0;
                const std::string_view tok = s.substr(sp + 1);
                if (std::from_chars(tok.data(), tok.data() + tok.size(), p).ec == std::errc()) period = p ? p : 1;
                s = trim(s.substr(0, sp));
            }
            if (s.ends_with(':')) {  // the time
                const size_t t0 = s.find_last_of(" \t");
                const std::string_view tok = s.substr(t0 == std::string_view::npos ? 0 : t0 + 1, s.size() - 1 - (t0 == std::string_view::npos ? 0 : t0 + 1));
                const double t = std::strtod(std::string(tok).c_str(), nullptr);
                when = t;
                if (first < 0 || t < first) first = t;  // (one CPU's samples after another's: not in time's order)
                last = std::max(last, t);
                s = t0 == std::string_view::npos ? std::string_view{} : trim(s.substr(0, t0));
                if (s.ends_with(']')) {  // (the CPU: "[003]")
                    const size_t ob = s.find_last_of('[');
                    if (ob != std::string_view::npos && (ob == 0 || s[ob - 1] == ' ' || s[ob - 1] == '\t')) {
                        u32 c = 0;
                        if (std::from_chars(s.data() + ob + 1, s.data() + s.size() - 1, c).ec == std::errc()) cpu = static_cast<int>(c);
                        s = trim(s.substr(0, ob));
                    }
                }
                const size_t t1 = s.find_last_of(" \t");  // the thread, and its name before it
                const std::string_view tt = s.substr(t1 == std::string_view::npos ? 0 : t1 + 1);
                if (std::from_chars(tt.data(), tt.data() + tt.size(), tid).ec == std::errc() && std::ranges::find(tids, tid) == tids.end()) tids.push_back(tid);
                if (t1 != std::string_view::npos) comm = trim(s.substr(0, t1));
            }
            continue;
        }
        if (!in_sample) continue;
        if (line[0] == '\t' || (line.size() > 2 && line[0] == ' ' && line[1] == ' ' && line[2] == ' ')) {
            // A frame: "ip symbol (dso)". The dso is the last group in
            // brackets, and starts with / or [ (a C++ name can end in
            // brackets too: an inlined frame has no dso).
            std::string_view s = trim(line);
            const size_t sp = s.find(' ');
            if (sp == std::string_view::npos) continue;
            s = trim(s.substr(sp + 1));
            F f;
            if (s.ends_with(')')) {
                int depth = 0;
                size_t open = std::string_view::npos;
                for (size_t k = s.size(); k-- > 0;) {
                    if (s[k] == ')') ++depth;
                    else if (s[k] == '(' && --depth == 0) {
                        open = k;
                        break;
                    }
                }
                if (open != std::string_view::npos) f.inlined = s.substr(open) == "(inlined)";
                if (open != std::string_view::npos && open + 1 < s.size() && (s[open + 1] == '/' || s[open + 1] == '[')) {
                    f.module = s.substr(open + 1, s.size() - open - 2);
                    s = trim(s.substr(0, open));
                }
            }
            // (symoff's: "name+0x1a", where in the function it was.)
            if (const size_t plus = s.rfind("+0x"); plus != std::string_view::npos && plus > 0) {
                u64 off = 0;
                const auto [end, ec] = std::from_chars(s.data() + plus + 3, s.data() + s.size(), off, 16);
                if (ec == std::errc() && end == s.data() + s.size()) {
                    s = s.substr(0, plus);
                    // (The sample's own place only: the innermost frame, past those inlined in it. One further
                    // out says where its call returns to.)
                    if (!f.module.empty() && std::ranges::all_of(frames, &F::inlined)) f.addr = off, out->insn_base = "symbol";
                }
            }
            f.name = s;
            frames.push_back(f);
            continue;
        }
        // The frame's source line (one perf left as "module[offset]", as found elsewhere).
        std::string_view file;
        u32 ln = 0;
        if (u64 off = 0; found && !frames.empty() && perf_module_offset(line, frames.back().module, &off))
            if (const auto it = found->find(perf_line_key(frames.back().module, off)); it != found->end()) {
                if (split_srcline(it->second, &file, &ln)) {
                    files.push_back(prefix + std::string(file));
                    frames.back().file = files.back();
                    frames.back().line = ln;
                    any_line = true;
                }
                continue;
            }
        if (!frames.empty() && split_srcline(line, &file, &ln)) {
            files.push_back(prefix + std::string(file));
            frames.back().file = files.back();
            frames.back().line = ln;
            any_line = true;
        }
    }
    flush();
    if (out->samples == 0) {
        if (err) *err = "perf recorded no samples";
        return false;
    }
    out->seconds = first >= 0 ? last - first : 0;
    out->threads = static_cast<u32>(tids.size());
    out->unit = "ns";
    if (!any_line) out->note = "No source lines: build the program with -g to see them.";
    return true;
}

// perf's context switches as waits. A sample of the "context-switches"
// event is where a thread stopped running (its stack); the switch records
// after it say when it ran again ("PERF_RECORD_SWITCH IN", for its thread)
// or that it was only preempted ("OUT preempt": it did not wait). Each wait
// comes out as a sample of that stack whose period is the nanoseconds it
// lasted, for parse_perf_script().
std::string perf_waits_as_samples(std::string_view text, std::stop_token stop) {
    struct Waiting {
        double at = 0;
        std::string head, frames;  // the sample's line (without its period) and its frames
        bool on = false;
    };
    std::unordered_map<u64, Waiting> waiting;
    std::unordered_map<u64, double> preempted;  // when each thread was last preempted
    std::string out;
    // A line's thread and time: "comm  tid  time: ...", the name may have spaces.
    auto parse_head = [](std::string_view line, u64* tid, double* at, std::string_view* rest) {
        const size_t colon = line.find(": ");
        const size_t end = colon == std::string_view::npos ? (line.ends_with(':') ? line.size() - 1 : std::string_view::npos) : colon;
        if (end == std::string_view::npos) return false;
        const std::string_view left = trim(line.substr(0, end));
        const size_t t0 = left.find_last_of(" \t");
        if (t0 == std::string_view::npos) return false;
        *at = std::strtod(std::string(left.substr(t0 + 1)).c_str(), nullptr);
        const std::string_view before = trim(left.substr(0, t0));
        const size_t t1 = before.find_last_of(" \t");
        const std::string_view tt = before.substr(t1 == std::string_view::npos ? 0 : t1 + 1);
        if (std::from_chars(tt.data(), tt.data() + tt.size(), *tid).ec != std::errc()) return false;
        *rest = end + 1 < line.size() ? trim(line.substr(end + 1)) : std::string_view{};
        return true;
    };
    size_t at = 0;
    Waiting* building = nullptr;  // the sample whose frames are being read
    while (at <= text.size() && !stop.stop_requested()) {
        const size_t nl = text.find('\n', at);
        const std::string_view line = text.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at);
        at = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        if (trim(line).empty()) {
            building = nullptr;
            continue;
        }
        if (line[0] == ' ' || line[0] == '\t') {
            if (building) building->frames.append(line).push_back('\n');
            continue;
        }
        building = nullptr;
        u64 tid = 0;
        double t = 0;
        std::string_view rest;
        if (!parse_head(line, &tid, &t, &rest)) continue;
        if (rest.starts_with("PERF_RECORD_SWITCH")) {
            Waiting& w = waiting[tid];
            if (rest.find("OUT") != std::string_view::npos) {
                if (rest.find("preempt") != std::string_view::npos) {
                    preempted[tid] = t;
                    w.on = false;  // (the sample just taken, if there was one, was of this preemption)
                } else if (w.on) {
                    w.at = t;  // (the switch itself: when it stopped)
                }
            } else if (rest.find("IN") != std::string_view::npos) {
                preempted.erase(tid);  // (it runs again: where it stops next is a stop of its own, however soon)
                if (!w.on) continue;
                const u64 ns = static_cast<u64>(std::llround(std::max(0.0, (t - w.at) * 1e9)));
                if (ns > 0) out += w.head + " " + std::to_string(ns) + "\n" + w.frames + "\n";
                w.on = false;
            }
            continue;
        }
        // A sample: where the thread stopped.
        Waiting& w = waiting[tid];
        const auto p = preempted.find(tid);
        w.on = !(p != preempted.end() && t - p->second < 1e-4 && t >= p->second);
        w.at = t;
        const size_t colon = line.find(": ");
        w.head = std::string(colon == std::string_view::npos ? line : line.substr(0, colon + 1));
        w.frames.clear();
        building = &w;
    }
    return out;
}

// ---------------------------------------------------------------- xctrace

namespace {

constexpr std::string_view kUnnamedFrame = "<deduplicated_symbol>";

// Just enough XML for xctrace's export: elements, their attributes, their
// text.
struct Tag {
    std::string_view name;
    std::string_view attrs;
    bool close = false, empty = false;
    std::string attr(std::string_view key) const {
        size_t at = 0;
        while ((at = attrs.find(key, at)) != std::string_view::npos) {
            const bool start = at == 0 || attrs[at - 1] == ' ' || attrs[at - 1] == '\t' || attrs[at - 1] == '\n';
            const size_t eq = at + key.size();
            if (start && eq + 1 < attrs.size() && attrs[eq] == '=' && (attrs[eq + 1] == '"' || attrs[eq + 1] == '\'')) {
                const char q = attrs[eq + 1];
                const size_t end = attrs.find(q, eq + 2);
                if (end == std::string_view::npos) return {};
                return entities_read(attrs.substr(eq + 2, end - eq - 2));
            }
            at = eq;
        }
        return {};
    }
};

}  // namespace

// The "time-profile" table: a row for each sample, with its thread, its
// weight and its backtrace (frames, the innermost first, each with its
// binary and, when there is debug information, its source line). What has
// come once is given an id and later only referred to (ref="id"). The
// "virtual-memory" table is the same with a fault in each row (its kind,
// its bytes: only new memory, "Zero Fill", is kept), and "syscall" with a
// system call in each (how long it took).
bool parse_xctrace(std::string_view xml, const std::string& prefix, Profile* out, std::string* err, const std::unordered_map<u64, XctraceName>* names, std::stop_token stop, bool by_shell) {
    enum Mode { kSamples, kFaults, kCalls } mode = kSamples;
    std::string_view weight_tag = "weight";
    std::unordered_map<std::string, std::string> ops;  // a fault's kind, by id
    std::string row_op;
    struct XFrame {
        std::string name, module, file;
        u32 line = 0;
        u64 addr = 0, load = 0;  // (where it is, and where its binary was loaded)
    };
    std::unordered_map<std::string, u64> weights;
    std::unordered_map<std::string, u64> loads;  // a binary's load address, by its id
    std::unordered_map<std::string, std::vector<u32>> backtraces;
    std::unordered_map<std::string, u32> frame_ids;
    std::unordered_map<std::string, std::string> binaries, paths, thread_names;  // (by the thread's id: "Main Thread", "worker")
    std::vector<XFrame> frames;
    std::vector<std::string> tids;
    u64 first = ~0ull, last = 0;
    bool any_line = false, any_row = false;
    std::vector<std::string> shell;  // (by_shell: its threads, and when the first of them was seen)
    double shell_from = -1;

    // The row being read.
    u64 row_weight = 0, row_thread = 0;
    double row_time = -1;  // (the row's time, in seconds)
    std::vector<u32> row_bt;
    bool in_row = false;
    // What is being read inside it.
    std::vector<u32>* bt = nullptr;  // a backtrace being defined
    std::string bt_id;
    int frame = -1;                  // a frame being defined
    std::string text_of;             // an element whose text is wanted: "weight:id", "path:id", "time"
    std::string text;
    std::vector<u32> building;
    std::vector<Profile::Frame> pf;

    size_t at = 0;
    while (at < xml.size()) {
        if (stop.stop_requested()) return reading_stopped(err);
        const size_t lt = xml.find('<', at);
        if (lt == std::string_view::npos) break;
        if (!text_of.empty()) text.append(xml.substr(at, lt - at));
        const size_t gt = xml.find('>', lt);
        if (gt == std::string_view::npos) break;
        at = gt + 1;
        std::string_view body = xml.substr(lt + 1, gt - lt - 1);
        if (body.empty() || body[0] == '?' || body[0] == '!') continue;
        Tag t;
        if (body[0] == '/') {
            t.close = true;
            body.remove_prefix(1);
        }
        if (!body.empty() && body.back() == '/') {
            t.empty = true;
            body.remove_suffix(1);
        }
        const size_t sp = body.find_first_of(" \t\n");
        t.name = body.substr(0, sp);
        t.attrs = sp == std::string_view::npos ? std::string_view{} : body.substr(sp + 1);

        if (t.close) {
            if (!text_of.empty() && (t.name == weight_tag || t.name == "path" || t.name == "sample-time" || t.name == "start-time" || t.name == "vm-op")) {
                const std::string value = entities_read(text);
                if (text_of.starts_with("op:")) {
                    ops[text_of.substr(3)] = value;
                    if (in_row) row_op = value;
                } else if (text_of.starts_with("weight:")) {
                    const u64 v = std::strtoull(value.c_str(), nullptr, 10);
                    weights[text_of.substr(7)] = v;
                    if (in_row) row_weight = v;
                } else if (text_of.starts_with("path:")) {
                    paths[text_of.substr(5)] = value;
                    if (frame >= 0) frames[static_cast<size_t>(frame)].file = prefix + value;
                } else if (text_of == "time") {
                    const u64 v = std::strtoull(value.c_str(), nullptr, 10);
                    first = std::min(first, v);
                    last = std::max(last, v);
                    if (in_row) row_time = static_cast<double>(v) * 1e-9;
                }
                text_of.clear();
                text.clear();
            } else if (t.name == "frame") {
                frame = -1;
            } else if (t.name == "tagged-backtrace" || t.name == "backtrace") {
                if (bt) {
                    backtraces[bt_id] = *bt;
                    if (in_row) row_bt = *bt;
                    bt = nullptr;
                }
            } else if (t.name == "row" && in_row) {
                in_row = false;
                // The shell that became the program: a Mac names a thread its
                // process had before an exec after the process ("sh"), and
                // /bin/sh is two (it picks the shell to be, and becomes it).
                // The first rows, then, within half a second; a script's own
                // sh comes after those two, and is kept.
                if (by_shell && row_thread < tids.size()) {
                    const std::string tid = tids[row_thread];
                    if (shell_from < 0) shell_from = row_time;
                    const bool known = std::ranges::find(shell, tid) != shell.end();
                    if (thread_names[tid] == "sh" && row_time - shell_from < 0.5 && (known || shell.size() < 2)) {
                        if (!known) shell.push_back(tid);
                        tids.clear();
                        first = ~0ull, last = 0;
                        continue;
                    }
                    by_shell = false;
                }
                any_row = true;
                if (mode == kFaults && row_op != "Zero Fill") continue;  // (memory that was there already: paged in, copied, cached)
                if (mode != kSamples && row_bt.empty()) continue;         // (no stack to put it on)
                pf.clear();
                for (const u32 f : row_bt) {
                    const XFrame& x = frames[f];
                    pf.push_back({x.name, x.module, x.file, x.line});
                }
                if (mode == kSamples && !row_bt.empty()) {  // (the innermost: where in its image the sample was)
                    const XFrame& x = frames[row_bt[0]];
                    if (x.load && x.addr >= x.load) pf[0].addr = x.addr - x.load, out->insn_base = "image";
                }
                out->add(pf, row_weight, row_thread, row_thread < tids.size() ? thread_names[tids[row_thread]] : std::string_view(), row_time);
            }
            continue;
        }

        const std::string id = t.attr("id"), ref = t.attr("ref");
        if (t.name == "schema" && !in_row) {
            const std::string name = t.attr("name");
            if (name == "virtual-memory") mode = kFaults, weight_tag = "size-in-bytes";
            else if (name == "syscall") mode = kCalls, weight_tag = "duration";
            continue;
        }
        if (t.name == "row") {
            in_row = true;
            row_weight = 0;
            row_time = -1;
            row_thread = 0;
            row_bt.clear();
            row_op.clear();
        } else if (!in_row) {
            continue;
        } else if (t.name == "vm-op") {
            if (!ref.empty()) row_op = ops[ref];
            else if (!t.empty) text_of = "op:" + id, text.clear();
        } else if (t.name == "sample-time" || t.name == "start-time") {
            if (!t.empty) text_of = "time", text.clear();
        } else if (t.name == "thread" && frame < 0 && !bt) {
            const std::string key = id.empty() ? ref : id;
            if (!key.empty() && std::ranges::find(tids, key) == tids.end()) tids.push_back(key);
            row_thread = static_cast<u64>(std::ranges::find(tids, key) - tids.begin());
            if (!id.empty()) {  // its name: what it says it is, without its number and its process ("worker (0x5bf25f) (spin, pid: 84305)")
                std::string name = t.attr("fmt");
                if (const size_t cut = name.find(" (0x"); cut != std::string::npos) name.resize(cut);
                thread_names[id] = name;
            }
        } else if (t.name == weight_tag && frame < 0) {
            if (!ref.empty()) row_weight = weights[ref];
            else if (!t.empty) text_of = "weight:" + id, text.clear();
        } else if ((t.name == "tagged-backtrace" || t.name == "backtrace") && !bt) {
            if (!ref.empty()) {
                if (auto it = backtraces.find(ref); it != backtraces.end()) row_bt = it->second;
            } else if (!t.empty) {
                building.clear();
                bt = &building;
                bt_id = id;
            }
        } else if (t.name == "frame" && bt) {
            if (!ref.empty()) {
                if (auto it = frame_ids.find(ref); it != frame_ids.end()) bt->push_back(it->second);
            } else {
                frames.push_back({t.attr("name"), {}, {}, 0, std::strtoull(t.attr("addr").c_str(), nullptr, 16), 0});
                if (frames.back().name.empty()) frames.back().name = t.attr("addr");
                else if (names && frames.back().name == kUnnamedFrame) {  // (what atos said of it)
                    const std::string a = t.attr("addr");
                    if (auto it = names->find(std::strtoull(a.c_str(), nullptr, 16)); it != names->end()) {
                        frames.back().name = it->second.name;
                        if (!it->second.file.empty()) frames.back().file = prefix + it->second.file, frames.back().line = it->second.line, any_line = true;
                    }
                }
                frame = static_cast<int>(frames.size() - 1);
                frame_ids[id] = static_cast<u32>(frame);
                bt->push_back(static_cast<u32>(frame));
                if (t.empty) frame = -1;
            }
        } else if (t.name == "binary" && frame >= 0) {
            if (!ref.empty()) frames[static_cast<size_t>(frame)].module = binaries[ref], frames[static_cast<size_t>(frame)].load = loads[ref];
            else {
                std::string path = t.attr("path");
                if (path.empty()) path = t.attr("name");
                binaries[id] = path;
                loads[id] = std::strtoull(t.attr("load-addr").c_str(), nullptr, 16);
                frames[static_cast<size_t>(frame)].module = path;
                frames[static_cast<size_t>(frame)].load = loads[id];
            }
        } else if (t.name == "source" && frame >= 0) {
            frames[static_cast<size_t>(frame)].line = static_cast<u32>(std::strtoul(t.attr("line").c_str(), nullptr, 10));
            any_line = true;
        } else if (t.name == "path" && frame >= 0) {
            if (!ref.empty()) frames[static_cast<size_t>(frame)].file = prefix + paths[ref];
            else if (!t.empty) text_of = "path:" + id, text.clear();
        }
    }
    if (!any_row || out->samples == 0) {
        if (err) *err = mode == kFaults ? "the Virtual Memory Trace saw no new memory" : mode == kCalls ? "the System Call Trace saw no calls" : "the Time Profiler recorded no samples";
        return false;
    }
    out->seconds = last > first ? static_cast<double>(last - first) * 1e-9 : 0;
    out->threads = static_cast<u32>(tids.size());
    out->unit = mode == kFaults ? "bytes" : "ns";
    if (!any_line) out->note = "No source lines: build the program with -g to see them.";
    return true;
}

std::vector<XctraceUnnamed> xctrace_unnamed(std::string_view xml, std::stop_token stop) {
    std::vector<XctraceUnnamed> out;
    std::unordered_map<std::string, std::pair<std::string, u64>> binaries;  // by id: path, load address
    std::unordered_map<std::string, std::set<u64>> addrs;                   // by binary's path
    u64 pending = 0;                                                        // an unnamed frame's address, its binary not yet seen
    bool any = false;
    for (size_t at = 0; !stop.stop_requested() && (at = xml.find('<', at)) != std::string_view::npos;) {
        const size_t gt = xml.find('>', at);
        if (gt == std::string_view::npos) break;
        std::string_view body = xml.substr(at + 1, gt - at - 1);
        at = gt + 1;
        if (body.empty() || body[0] == '?' || body[0] == '!') continue;
        Tag t;
        if (body[0] == '/') {
            if (body.substr(1).starts_with("frame")) pending = 0;
            continue;
        }
        if (body.back() == '/') body.remove_suffix(1);
        const size_t sp = body.find_first_of(" \t\n");
        t.name = body.substr(0, sp);
        t.attrs = sp == std::string_view::npos ? std::string_view{} : body.substr(sp + 1);
        if (t.name == "frame") {
            pending = t.attr("name") == kUnnamedFrame ? std::strtoull(t.attr("addr").c_str(), nullptr, 16) : 0;
        } else if (t.name == "binary") {
            // (One given in full, whether or not it has an id to be named by later; else the one referred to.)
            const std::string id = t.attr("id"), ref = t.attr("ref");
            std::pair<std::string, u64> it;
            if (!ref.empty()) {
                if (const auto known = binaries.find(ref); known != binaries.end()) it = known->second;
            } else {
                it = {t.attr("path"), std::strtoull(t.attr("load-addr").c_str(), nullptr, 16)};
                if (it.first.empty()) it.first = t.attr("name");
                if (!id.empty()) binaries[id] = it;
            }
            if (pending) {
                if (!it.first.empty()) {
                    addrs[it.first].insert(pending);
                    if (std::ranges::find(out, it.first, &XctraceUnnamed::binary) == out.end()) out.push_back({it.first, it.second, {}});
                    any = true;
                }
                pending = 0;
            }
        }
    }
    if (!any) return {};
    for (XctraceUnnamed& u : out) u.addrs.assign(addrs[u.binary].begin(), addrs[u.binary].end());
    return out;
}

void read_atos(std::string_view text, const std::vector<u64>& addrs, std::unordered_map<u64, XctraceName>* names) {
    size_t k = 0;
    for (size_t at = 0; at < text.size() && k < addrs.size(); ++k) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = trim(text.substr(at, nl - at));
        at = nl + 1;
        const size_t in = l.find(" (in ");
        if (in == std::string_view::npos || in == 0) continue;  // (an address alone: atos knew nothing of it)
        XctraceName n;
        n.name = std::string(l.substr(0, in));
        // "(file:line)" at the end, where it has debug information.
        if (l.ends_with(')')) {
            const size_t open = l.rfind('(');
            const std::string_view place = l.substr(open + 1, l.size() - open - 2);
            if (const size_t colon = place.rfind(':'); open > in + 4 && colon != std::string_view::npos && place.starts_with('/')) {
                n.file = std::string(place.substr(0, colon));
                n.line = static_cast<u32>(std::strtoul(std::string(place.substr(colon + 1)).c_str(), nullptr, 10));
            }
        }
        (*names)[addrs[k]] = std::move(n);
    }
}

const char* profiler_for(std::string_view system) { return system.starts_with("Darwin") ? "xctrace" : "perf"; }

// ---------------------------------------------------------------- recording

std::unordered_map<u64, AllocPlace> alloc_places(std::string_view text) {
    std::unordered_map<u64, AllocPlace> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with("a ")) continue;
        // "a ADDR BASE IMAGE\tSYMBOL"
        const std::string_view rest = line.substr(2);
        const size_t sp1 = rest.find(' '), sp2 = sp1 == std::string_view::npos ? sp1 : rest.find(' ', sp1 + 1);
        if (sp2 == std::string_view::npos) continue;
        const u64 addr = std::strtoull(std::string(rest.substr(0, sp1)).c_str(), nullptr, 16);
        AllocPlace p;
        p.base = std::strtoull(std::string(rest.substr(sp1 + 1, sp2 - sp1 - 1)).c_str(), nullptr, 16);
        const std::string_view tail = rest.substr(sp2 + 1);
        const size_t tab = tail.find('\t');
        p.image = tail.substr(0, tab);
        if (tab != std::string_view::npos) p.symbol = tail.substr(tab + 1);
        out.emplace(addr, std::move(p));
    }
    return out;
}

// A frame of the allocator itself: malloc and its kin, operator new (by its
// name or as mangled), and the standard library's allocators around it.
// Folded into the frame that called them (the program's own), as a time
// profile's leaf would be the program's.
bool allocator_frame(std::string_view n) {
    for (const std::string_view exact : {"malloc", "calloc", "realloc", "reallocf", "posix_memalign", "aligned_alloc", "memalign", "valloc", "pvalloc", "free"})
        if (n == exact) return true;
    for (const std::string_view start : {"operator new", "_Znw", "_Zna", "_malloc_type_", "malloc_type_", "__libc_malloc", "__libc_calloc", "__libc_realloc", "__libc_memalign",
                                         "_int_malloc", "std::allocator", "std::__1::allocator", "std::__new_allocator", "__gnu_cxx::new_allocator", "std::__1::__libcpp_allocate",
                                         "std::__1::__libcpp_operator_new", "std::__libcpp_allocate", "std::__1::__allocate_at_least", "std::__allocate_at_least"})
        if (n.starts_with(start)) return true;
    return false;
}

bool parse_alloc(std::string_view text, const std::unordered_map<u64, AllocName>& names, Profile* all, Profile* held, std::string* err, std::stop_token stop) {
    if (!text.starts_with("blit-alloc 1")) {
        if (err) *err = "not what blit's allocation sampler writes";
        return false;
    }
    const std::unordered_map<u64, AllocPlace> places = alloc_places(text);
    u64 bytes = 0, count = 0, rate = 0;
    std::vector<std::string> keep;  // (names made here, which the frames point into)
    keep.reserve(1024);
    std::unordered_map<u64, AllocName> made;
    auto name_of = [&](u64 addr) -> const AllocName& {
        if (const auto it = names.find(addr); it != names.end()) return it->second;
        auto [it, fresh] = made.try_emplace(addr);
        if (fresh) {
            AllocName& n = it->second;
            if (const auto pl = places.find(addr); pl != places.end()) {
                n.module = pl->second.image;
                n.name = !pl->second.symbol.empty() ? demangled(pl->second.symbol) : "[" + std::string(base_name(pl->second.image)) + "]";
            } else {
                n.name = std::format("0x{:x}", addr);
            }
        }
        return it->second;
    };
    std::vector<Profile::Frame> frames;
    bool folded = false;
    size_t at = 0;
    while (at < text.size()) {
        if (stop.stop_requested()) return reading_stopped(err);
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with("total ")) {
            std::sscanf(std::string(line).c_str(), "total %llu %llu", reinterpret_cast<unsigned long long*>(&bytes), reinterpret_cast<unsigned long long*>(&count));
            continue;
        }
        if (line.starts_with("rate ")) {
            rate = std::strtoull(std::string(line.substr(5)).c_str(), nullptr, 10);
            continue;
        }
        if (!line.starts_with("s ")) continue;
        // "s WEIGHT SIZE LIVE ADDR ..." (the innermost frame first)
        std::vector<std::string_view> words;
        for (size_t k = 2; k < line.size();) {
            size_t e = line.find(' ', k);
            if (e == std::string_view::npos) e = line.size();
            if (e > k) words.push_back(line.substr(k, e - k));
            k = e + 1;
        }
        if (words.size() < 3) continue;
        const u64 weight = std::strtoull(std::string(words[0]).c_str(), nullptr, 10);
        const bool live = words[2] == "1";
        frames.clear();
        for (size_t k = 3; k < words.size(); ++k) {
            const AllocName& n = name_of(std::strtoull(std::string(words[k]).c_str(), nullptr, 16));
            frames.push_back({n.name, n.module, n.file, n.line});
        }
        // (The allocator's own frames, innermost, folded into their caller: one kept.)
        size_t inner = 0;
        while (inner + 1 < frames.size() && allocator_frame(frames[inner].name)) ++inner;
        if (inner) frames.erase(frames.begin(), frames.begin() + static_cast<std::ptrdiff_t>(inner)), folded = true;
        const std::string_view who = base_name(all->program);
        all->add(frames, weight, 0, who);
        if (live) held->add(frames, weight, 0, who);
    }
    if (all->samples == 0) {
        if (err) *err = "no allocation was sampled (" + std::to_string(count) + " allocations, " + std::to_string(bytes) + " bytes)";
        return false;
    }
    all->unit = held->unit = "bytes";
    // (The sampling's interval in words: "64 KB", or "byte" for every one.)
    const std::string every = rate > 1 ? size_text(rate) : std::string("byte");
    all->note = std::format("{} allocations, {}; sampled every {}", count, size_text(bytes), every);
    if (folded) all->note += "; malloc and operator new folded into their callers";
    // (What is held, where it is little: leaks smaller than the interval
    // may not have been sampled at all, said with how to sample them all.)
    held->note = size_text(held->weight) + " still held at the end (sampled)";
    if (rate > 1 && held->weight < 4 * rate)
        held->note += std::format(": leaks smaller than {} may be missed (one allocation is sampled for each {} allocated); BLIT_ALLOC_RATE=1 in the run's environment samples every one", every, every);
    return true;
}

namespace {

// A program the job runs: here, or on another machine through its agent.
struct Run {
    std::shared_ptr<Remote> remote;  // null: here
    pid_t pid = -1;
    u32 rid = 0;
    int out = -1, err = -1;
    bool missing = false;  // (here: it could not be started, as no program of its name is on the PATH)
    void signal(int sig) const {
        if (remote) remote->kill(rid, sig);
        else if (pid > 0) ::kill(-pid, sig);  // (its whole group: the profiler and what it runs)
    }
};

// A command given a file as its stdin, by a shell that becomes it. (env:
// variables, "NAME=value", the shell sets itself: a Mac's takes DYLD_ ones
// out of what it is given.)
std::vector<std::string> reading_from(const std::string& input, const std::vector<std::string>& argv, const std::vector<std::string>& env = {}) {
    std::vector<std::string> out{"/bin/sh", "-c", std::string(env.empty() ? "" : "while [ \"$1\" != -- ]; do export \"$1\"; shift; done; shift; ") + "exec \"$@\" < \"$0\"", input};
    if (!env.empty()) {
        out.insert(out.end(), env.begin(), env.end());
        out.push_back("--");
    }
    out.insert(out.end(), argv.begin(), argv.end());
    return out;
}

// (env: more of the environment, "NAME=value", put in the program's own:
// here only, and not through a program, so that a Mac keeps DYLD_ ones.)
// (input: the file it reads as its stdin, there; "": it reads nothing.)
bool start(const std::shared_ptr<Remote>& remote, const std::vector<std::string>& argv, const std::string& cwd, Run* run, std::string* err,
           const std::vector<std::string>& env = {}, const std::string& input = {}) {
    run->remote = remote;
    if (remote && !input.empty()) return start(remote, reading_from(input, argv), cwd, run, err, env);
    if (remote) {
        RemoteProc p;
        p.keep = p.work = true;  // (a long run outlives a dropped connection, and counts as working)
        if (!remote->spawn(argv, cwd, {}, &p, err)) return false;
        ::close(p.in);  // (it reads nothing)
        run->rid = p.id;
        run->out = p.out;
        run->err = p.err;
        return true;
    }
    std::vector<std::string> vars = env;  // (env's, then what of blit's own they do not name)
    for (char** e = environ; !env.empty() && e && *e; ++e) {
        const std::string_view have(*e);
        const size_t eq = have.find('=');
        if (std::ranges::none_of(env, [&](const std::string& v) { return v.compare(0, eq + 1, have.substr(0, eq + 1)) == 0; })) vars.emplace_back(have);
    }
    ProcessSpec spec;
    spec.argv = argv;
    spec.cwd = cwd;
    spec.env = env.empty() ? nullptr : &vars;
    if (!input.empty()) spec.in = Stdio::kFile, spec.in_file = input;
    spec.err = Stdio::kPipe;
    spec.group = true;
    Process p;
    if (std::string why; !process_start(spec, &p, &why)) {
        run->missing = errno == ENOENT && argv[0].find('/') == std::string::npos;
        *err = "cannot run " + argv[0] + ": " + why;
        return false;
    }
    run->pid = p.pid;
    run->out = p.out;
    run->err = p.err;
    return true;
}

// What ends a program if its reader is asked to stop.
using Ends = std::optional<std::stop_callback<std::function<void()>>>;

// A program's exit status, waited for: a shell's 128 and more for one a
// signal ended. (`ends` goes once it has ended and before it is waited
// for: until then its number is still its own.)
int exit_status(pid_t pid, Ends* ends) {
    siginfo_t info{};
    while (::waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {}
    ends->reset();
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
}

// Reads what it prints until it ends, and its exit status. (`keep`: the
// most of its output kept, its end. `stop`: asked to stop, it is killed,
// and what it runs.)
int finish(Run& run, std::string* out, std::string* err, size_t keep = std::string::npos, std::stop_token stop = {}) {
    Ends ends;
    ends.emplace(std::move(stop), [&run] { run.signal(SIGKILL); });
    bool out_open = true, err_open = true;
    char buf[65536];
    while (out_open || err_open) {
        pollfd fds[2] = {{out_open ? run.out : -1, POLLIN, 0}, {err_open ? run.err : -1, POLLIN, 0}};
        if (::poll(fds, 2, -1) < 0 && errno != EINTR) break;
        auto drain = [&](int fd, std::string* into, bool& open, short rev) {
            if (!(rev & (POLLIN | POLLHUP | POLLERR))) return;
            const ssize_t k = ::read(fd, buf, sizeof buf);
            if (k > 0) {
                if (into) {
                    into->append(buf, static_cast<size_t>(k));
                    if (into->size() > keep + keep / 2) into->erase(0, into->size() - keep);
                }
            } else if (k == 0 || errno != EINTR) {
                ::close(fd);
                open = false;
            }
        };
        if (out_open) drain(run.out, out, out_open, fds[0].revents);
        if (err_open) drain(run.err, err, err_open, fds[1].revents);
    }
    if (out && out->size() > keep) out->erase(0, out->size() - keep);
    if (err && err->size() > keep) err->erase(0, err->size() - keep);
    if (run.remote) return run.remote->wait(run.rid);
    return exit_status(run.pid, &ends);
}

std::string last_line(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    const size_t nl = s.rfind('\n');
    return nl == std::string::npos ? s : s.substr(nl + 1);
}

// What a ROCm tool said last that is not its log's own news (glog's lines:
// "W1228 17:19:07.214421    1678 tool.cpp:4484] ... waiting for 0 children to
// exit", and the files it opened, which it logs as errors).
std::string last_said(const std::string& s) {
    std::string last;
    for (size_t at = 0; at < s.size();) {
        const size_t nl = std::min(s.find('\n', at), s.size());
        std::string_view l(s.data() + at, nl - at);
        at = nl + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        const bool logged = l.size() > 5 && (l[0] == 'I' || l[0] == 'W' || l[0] == 'E') && std::ranges::all_of(l.substr(1, 4), [](char c) { return c >= '0' && c <= '9'; }) && l[5] == ' ';
        if (l.empty() || (logged && (l[0] != 'E' || l.find("] Opened result file") != std::string_view::npos))) continue;
        last = l;
    }
    return last;
}

// xctrace through xcrun, with Xcode's developer folder when the one chosen
// is only the command line tools (which have no xctrace).
const std::vector<std::string> kXctrace = {
    "/bin/sh", "-c",
    "if ! xcrun --find xctrace >/dev/null 2>&1 && [ -d /Applications/Xcode.app/Contents/Developer ]; then "
    "DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer; export DEVELOPER_DIR; fi; exec xcrun xctrace \"$@\"",
    "xctrace"};
// The same to record. DTServiceHub, which xctrace starts, writes the raw
// trace to the user's temporary folder (Darwin's own, whatever TMPDIR says)
// and nothing takes it away: hundreds of megabytes for a program of seconds,
// a hundred gigabytes for one that hung. So a watch, begun before the shell
// becomes xctrace, notes which file this xctrace's own hub has open, and
// removes that one when xctrace has ended, however it did. A process of
// launchd's in a group of its own: what stops or kills the recording, or
// blit, leaves it to do so. A hub that outlives its xctrace (killed) would
// write on: two seconds later it is ended. A recording can be over before the
// watch has seen its hub's file (a short one, or a busy Mac, where a look
// takes seconds): then it is the one raw trace made since that nothing has
// open, if no other recording of the user's runs, and stays where in doubt.
const std::vector<std::string> kXctraceRecord = {
    "/bin/sh", "-c",
    "dir=$(getconf DARWIN_USER_TEMP_DIR 2>/dev/null)\n"
    "had=$(cd \"${dir:-/nowhere}\" 2>/dev/null && ls | grep \"^instruments.*[.]ktrace\\$\")\n"
    "(set -m; /bin/sh -c '"
    "cd /; hub=; file=\n"
    "held() { file=$(/usr/sbin/lsof -a -p \"$hub\" -Fn 2>/dev/null | sed -n \"s,^n\\(/.*/T/instruments[A-Za-z0-9_]*\\.ktrace\\)\\$,\\1,p\" | head -n 1); }\n"
    "while kill -0 \"$1\" 2>/dev/null; do\n"
    "  [ -n \"$hub\" ] || hub=$(/usr/bin/pgrep -x -P \"$1\" DTServiceHub | head -n 1)\n"
    "  if [ -n \"$file\" ]; then sleep 0.5; else [ -z \"$hub\" ] || held; sleep 0.1; fi\n"
    "done\n"
    "if [ -n \"$hub\" ]; then\n"
    "n=0; while [ $n -lt 20 ] && kill -0 \"$hub\" 2>/dev/null; do sleep 0.1; n=$((n + 1)); done\n"
    "case $(ps -o comm= -p \"$hub\" 2>/dev/null) in *DTServiceHub) kill -STOP \"$hub\"; [ -n \"$file\" ] || held; kill -KILL \"$hub\" ;; esac\n"
    "fi\n"
    "if [ -z \"$file\" ] && cd \"${2:-/nowhere}\" 2>/dev/null && ! /usr/bin/pgrep -U \"$(id -u)\" -x \"xctrace|Instruments\" >/dev/null; then\n"
    "  for f in instruments*.ktrace; do\n"
    "    [ -f \"$f\" ] && ! printf \"%s\\n\" \"$3\" | grep -qxF -- \"$f\" && [ -z \"$(/usr/sbin/lsof -t -- \"$f\" 2>/dev/null)\" ] || continue\n"
    "    [ -z \"$file\" ] || exit 0\n"
    "    file=$2/$f\n"
    "  done\n"
    "fi\n"
    "[ -z \"$file\" ] || rm -f -- \"$file\"' blit-xctrace-watch $$ \"$dir\" \"$had\" </dev/null >/dev/null 2>&1 &)\n" +
        kXctrace[2],
    "xctrace"};

// The allocation sampler blit carries (src/alloc, built with it), and
// where it is written out to be put into a program: blit's cache folder
// (the user's alone), under a name that changes with it.
#if BLIT_HAS_EMBED && defined(BLIT_ALLOC_HERE)
#if __has_embed(BLIT_ALLOC_HERE)
#define BLIT_ALLOC_EMBEDDED 1
#endif
#endif
#if defined(BLIT_ALLOC_EMBEDDED)
constexpr unsigned char kAllocLib[] = {
#embed BLIT_ALLOC_HERE
};
// (Its sum: a compiler cache sees a change in it here, as remote.cpp's agents'.)
#if __has_include("alloc_sums.h")
#include "alloc_sums.h"
#endif
#endif

// Whether that file is what blit wrote there: a file of the user's own
// (not a link to one), which no one else may write, with those bytes.
bool ours_as_written(const std::string& path, std::string_view bytes) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st{};
    std::string have;
    if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == ::geteuid() && !(st.st_mode & (S_IWGRP | S_IWOTH)) && static_cast<u64>(st.st_size) == bytes.size()) {
        char buf[65536];
        for (ssize_t k; have.size() < bytes.size() && ((k = ::read(fd, buf, sizeof buf)) > 0 || (k < 0 && errno == EINTR));)
            if (k > 0) have.append(buf, static_cast<size_t>(k));
    }
    ::close(fd);
    return have == bytes;
}

}  // namespace

std::string alloc_library(std::string* err) {
#if defined(BLIT_ALLOC_EMBEDDED)
    const std::string_view bytes(reinterpret_cast<const char*>(kAllocLib), sizeof kAllocLib);
    const u64 h = fnv1a(bytes, kFnvShortStart);
    // (Read back before it is put into a program: a file there that is not
    // as blit wrote it is written again, to a new file moved into its place.)
    const std::string cache = cache_dir();
    if (cache.empty()) return *err = "no cache folder to write the allocation sampler to", std::string();
    // (Nor under a name LD_PRELOAD cannot take.)
    const std::string dir = cache.find_first_of(" :") == std::string::npos ? cache + "/alloc" : private_tmp();
#if defined(__APPLE__)
    const std::string path = std::format("{}/blit-alloc-{:016x}.dylib", dir, h);
#else
    const std::string path = std::format("{}/blit-alloc-{:016x}.so", dir, h);
#endif
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec || ::chmod(dir.c_str(), 0700) != 0) return *err = "cannot write the allocation sampler to " + dir, std::string();
    if (ours_as_written(path, bytes)) return path;
    std::string part = path + ".XXXXXX";
    const int fd = ::mkstemp(part.data());
    if (fd < 0) return *err = "cannot write the allocation sampler to " + dir, std::string();
    size_t done = 0;
    while (done < bytes.size()) {
        const ssize_t k = ::write(fd, bytes.data() + done, bytes.size() - done);
        if (k > 0) done += static_cast<size_t>(k);
        else if (errno != EINTR) break;
    }
    const bool ok = done == bytes.size() && ::fchmod(fd, 0700) == 0;
    ::close(fd);
    if (!ok || ::rename(part.c_str(), path.c_str()) != 0) {
        ::unlink(part.c_str());
        return *err = "cannot write the allocation sampler to " + dir, std::string();
    }
    return path;
#else
    *err = "this blit was built without its allocation sampler";
    return {};
#endif
}

// Whether most samples' stacks are cut short, as perf walks them by frame
// pointers through code built without them: the outermost frame of most is
// not where a program or a thread starts (_start, main, clone, start_thread)
// but wherever the walk lost its way.
bool stacks_cut(const Profile& p) {
    if (p.nodes.empty() || p.samples < 50 || p.nodes[0].total == 0) return false;
    auto entry = [](std::string_view n) {
        for (const char* e : {"_start", "main", "start", "thread_start", "_dl_start_user", "__libc_start_main", "__libc_start_call_main", "start_thread", "clone", "clone3", "__clone",
                              "__clone3", "__GI___clone", "__GI___clone3", "__pthread_start", "_pthread_start"})
            if (n == e) return true;
        return n.starts_with("main(") || n.starts_with("__libc_start");
    };
    u64 cut = 0;
    for (const u32 k : p.nodes[0].kids)
        if (k < p.nodes.size() && p.nodes[k].func < p.funcs.size() && !entry(p.funcs[p.nodes[k].func].name)) cut += p.nodes[k].total;
    return cut * 2 > p.nodes[0].total;
}

namespace {

// perf script's source lines that perf left as "module[offset]" (perf 7.3.6
// gives no file and line where 7.3.4 did, built as Arch builds it) found by
// addr2line, on the machine the modules are on, each module's offsets at
// once, each offset once: "file:line" by perf_line_key(module, offset), for
// parse_perf_script; those it does not know (no debug information) left
// out. A perf that finds them itself leaves none such: then nothing is run.
std::unordered_map<std::string, std::string> perf_lines_found(std::string_view text, const std::shared_ptr<Remote>& remote, const std::stop_token& stop) {
    std::map<std::string, std::vector<u64>, std::less<>> by_module;
    std::unordered_map<std::string, std::string> found;
    std::string_view module;  // (the last frame's)
    for (size_t at = 0; at < text.size() && !stop.stop_requested();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        const std::string_view t = trim(line);
        if (line.starts_with('\t') || line.starts_with("   ")) {  // a frame: "ip symbol (module)"
            module = {};
            if (t.ends_with(')')) {
                const size_t open = t.rfind(" (");
                if (open != std::string_view::npos && t.size() > open + 3 && t[open + 2] == '/') module = t.substr(open + 2, t.size() - open - 3);
            }
        } else if (u64 off = 0; line.starts_with("  ") && perf_module_offset(t, module, &off)) {  // its source line, as "name[offset]"
            auto it = by_module.find(module);
            if (it == by_module.end()) it = by_module.emplace(std::string(module), std::vector<u64>{}).first;
            it->second.push_back(off);
        }
        at = nl + 1;
    }
    for (auto& [mod, offsets] : by_module) {
        std::ranges::sort(offsets);
        offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
        for (size_t from = 0; from < offsets.size() && !stop.stop_requested(); from += 400) {
            const size_t to = std::min(offsets.size(), from + 400);
            std::vector<std::string> argv{"addr2line", "-e", mod};
            for (size_t k = from; k < to; ++k) argv.push_back(std::format("0x{:x}", offsets[k]));
            Run r;
            std::string said, ignore;
            if (!start(remote, argv, "", &r, &ignore)) return found;  // (no addr2line there: as perf gave them)
            finish(r, &said, &ignore, std::string::npos, stop);
            size_t k = from;
            for (size_t a = 0; a < said.size() && k < to; ++k) {
                size_t e = said.find('\n', a);
                if (e == std::string::npos) e = said.size();
                std::string_view l = std::string_view(said).substr(a, e - a);
                if (const size_t d = l.find(" (discriminator"); d != std::string_view::npos) l = l.substr(0, d);
                std::string_view file;
                u32 n = 0;
                if (!l.starts_with("??") && split_srcline(l, &file, &n) && n > 0) found[perf_line_key(mod, offsets[k])] = std::string(l);
                a = e + 1;
            }
        }
    }
    return found;
}

// What a program prints, written to a file as it comes (perf script's
// text, which may be gigabytes: not held in memory), and its errors' end;
// its exit status. (failed: errno, where the text could not all be written.
// The program is ended then: half its text would be read as all of it.)
int finish_to(Run& run, int to, std::string* err, int* failed, std::stop_token stop) {
    Ends ends;
    ends.emplace(std::move(stop), [&run] { run.signal(SIGKILL); });
    bool out_open = true, err_open = true;
    char buf[1 << 16];
    *failed = 0;
    while (out_open || err_open) {
        pollfd fds[2] = {{out_open ? run.out : -1, POLLIN, 0}, {err_open ? run.err : -1, POLLIN, 0}};
        if (::poll(fds, 2, -1) < 0 && errno != EINTR) break;
        for (int i = 0; i < 2; ++i) {
            bool& open = i == 0 ? out_open : err_open;
            if (!open || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            const ssize_t k = ::read(fds[i].fd, buf, sizeof buf);
            if (k > 0) {
                if (i == 1) {
                    err->append(buf, static_cast<size_t>(k));
                    if (err->size() > 96 * 1024) err->erase(0, err->size() - 64 * 1024);
                } else {
                    for (ssize_t done = 0; !*failed && done < k;) {
                        const ssize_t w = ::write(to, buf + done, static_cast<size_t>(k - done));
                        if (w > 0) done += w;
                        else if (w == 0 || errno != EINTR) *failed = w == 0 ? ENOSPC : errno, run.signal(SIGTERM);  // (the disk full: what still comes is read and dropped)
                    }
                }
            } else if (k == 0 || errno != EINTR) {
                ::close(fds[i].fd);
                open = false;
            }
        }
    }
    if (run.remote) return run.remote->wait(run.rid);
    return exit_status(run.pid, &ends);
}

// A file's text, mapped (the system's pages, read as they are needed),
// until it goes.
struct Mapped {
    void* at = MAP_FAILED;
    size_t size = 0;
    std::string_view text() const { return at == MAP_FAILED ? std::string_view() : std::string_view(static_cast<const char*>(at), size); }
    explicit Mapped(int fd) {
        struct stat st{};
        if (::fstat(fd, &st) == 0 && st.st_size > 0) {
            size = static_cast<size_t>(st.st_size);
            at = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
            if (at != MAP_FAILED) ::madvise(at, size, MADV_SEQUENTIAL);
        }
    }
    ~Mapped() {
        if (at != MAP_FAILED) ::munmap(at, size);
    }
    Mapped(const Mapped&) = delete;
    Mapped& operator=(const Mapped&) = delete;
};

// perf script run, its text written to a file of the temporary folder's
// as it comes (unlinked at once: it goes with its descriptor) rather than
// held, then mapped to be read: `fd` the file (-1: it could not be made).
// (False: it could not be started, or its text not written; `err` says why.)
bool perf_script_to_file(const std::shared_ptr<Remote>& remote, const std::vector<std::string>& argv, const std::string& cwd, std::string* err, int* fd, int* code,
                         const std::stop_token& stop) {
    const char* tmp = std::getenv("TMPDIR");
    std::string path = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-perf-script-XXXXXX";
    *fd = ::mkstemp(path.data());
    if (*fd < 0) return *err = "cannot make a file in " + parent_of(path) + " for perf's text", false;
    ::unlink(path.c_str());
    Run r;
    if (!start(remote, argv, cwd, &r, err)) {
        ::close(*fd);
        *fd = -1;
        return false;
    }
    int failed = 0;
    *code = finish_to(r, *fd, err, &failed, stop);
    if (!failed) return true;
    ::close(*fd);
    *fd = -1;
    return *err = "perf's text could not be written to " + parent_of(path) + ": " + std::strerror(failed), false;
}

// What a page fault of a perf recording counts for, on the machine it is
// read on: a page's bytes. (huge: a program there has transparent huge
// pages without asking, and a fault of one counts as a page too.)
u64 page_bytes(const std::shared_ptr<Remote>& remote, bool* huge, const std::stop_token& stop) {
    Run pg;
    std::string out, ignore;
    *huge = false;
    if (!start(remote, {"/bin/sh", "-c", "getconf PAGESIZE; cat /sys/kernel/mm/transparent_hugepage/enabled 2>/dev/null; :"}, "", &pg, &ignore) || finish(pg, &out, &ignore, std::string::npos, stop) != 0) return 4096;
    *huge = out.find("[always]") != std::string::npos;
    const u64 n = std::strtoull(out.c_str(), nullptr, 10);
    return n >= 512 ? n : 4096;
}

// What a perf recording is of, by its events (`perf evlist`'s lines: a name
// each, with its modifiers): page faults only, memory; context switches
// only, waiting; anything else, time.
ProfileRequest::Kind perf_kind(std::string_view events) {
    bool faults = false, switches = false, others = false;
    for (size_t at = 0; at < events.size();) {
        const size_t nl = std::min(events.find('\n', at), events.size());
        std::string_view name = trim(events.substr(at, nl - at));
        at = nl + 1;
        name = name.substr(0, name.find(':'));
        if (name.empty() || name[0] == '#' || name == "dummy") continue;
        if (name == "page-faults" || name == "faults" || name == "minor-faults" || name == "major-faults") faults = true;
        else if (name == "context-switches" || name == "cs") switches = true;
        else others = true;
    }
    return others || faults == switches ? ProfileRequest::kTime : faults ? ProfileRequest::kMemory : ProfileRequest::kWaiting;
}

// The sampler's addresses named, with their source lines: by atos on a Mac
// (an image's addresses at a time, with its base), by addr2line elsewhere.
// The system's own images are left to the names dladdr gave. (`missing`:
// that the one to name them with is not installed, when it is not.) Each
// with the calls inlined at it, innermost first, where addr2line says them.
std::unordered_map<u64, std::vector<AllocName>> alloc_chains(std::string_view text, std::string* missing, const std::stop_token& stop) {
    std::unordered_map<u64, std::vector<AllocName>> out;
    std::map<std::pair<std::string, u64>, std::vector<u64>> by_image;
    for (const auto& [addr, pl] : alloc_places(text)) {
        if (pl.image.starts_with("/usr/lib") || pl.image.starts_with("/System") || pl.image.starts_with("/lib")) continue;
        by_image[{pl.image, pl.base}].push_back(addr);
    }
    for (auto& [img, addrs] : by_image) {
        const auto& [image, base] = img;
#if !defined(__APPLE__)
        // (A shared object's addresses, and a position-independent program's, are offsets from its base.)
        char head[18] = {};
        bool shared = true;
        if (FILE* f = std::fopen(image.c_str(), "rb")) {
            shared = std::fread(head, 1, sizeof head, f) == sizeof head && head[16] == 3;
            std::fclose(f);
        }
#endif
        for (size_t from = 0; from < addrs.size() && !stop.stop_requested(); from += 400) {
            const size_t to = std::min(addrs.size(), from + 400);
#if defined(__APPLE__)
            std::vector<std::string> argv{"atos", "-fullPath", "-o", image, "-l", std::format("0x{:x}", base)};
            for (size_t k = from; k < to; ++k) argv.push_back(std::format("0x{:x}", addrs[k]));
#else
            // (Each a return address, from backtrace(): the call is the byte
            // before it. The address itself can be the first of a function
            // inlined after the call, as a fortified memset is, and named so.)
            std::vector<std::string> argv{"addr2line", "-C", "-f", "-i", "-a", "-e", image};
            for (size_t k = from; k < to; ++k) argv.push_back(std::format("0x{:x}", (shared ? addrs[k] - base : addrs[k]) - 1));
#endif
            Run r;
            std::string said, ignore;
            if (!start(nullptr, argv, "", &r, &ignore)) {
                if (!r.missing) break;
                *missing = not_installed(argv[0], {});  // (nor will it be for the next image)
                return out;
            }
            finish(r, &said, &ignore, std::string::npos, stop);
            std::vector<std::string_view> lines;
            for (size_t at = 0; at < said.size();) {
                size_t nl = said.find('\n', at);
                if (nl == std::string::npos) nl = said.size();
                lines.push_back(std::string_view(said).substr(at, nl - at));
                at = nl + 1;
            }
#if defined(__APPLE__)
            for (size_t k = from; k < to; ++k) {
                AllocName n;
                n.module = image;
                // "name (in image) (file:line)", or "0x... (in image)": no name known
                if (k - from >= lines.size()) break;
                const std::string_view l = lines[k - from];
                const size_t in = l.find(" (in ");
                if (in == std::string_view::npos || l.starts_with("0x")) continue;
                n.name = l.substr(0, in);
                if (l.ends_with(")")) {
                    const size_t open = l.rfind('(');
                    std::string_view where = l.substr(open + 1, l.size() - open - 2);
                    std::string_view file;
                    u32 line = 0;
                    if (open > in + 4 && split_srcline(where, &file, &line)) n.file = file, n.line = line;
                }
                out[addrs[k]].push_back(std::move(n));
            }
#else
            // The address ("0x..."), then two lines for each function there:
            // its name ("??": not known), then "file:line" ("??:0").
            size_t k = from;
            bool begun = false;
            for (size_t at = 0; at < lines.size();) {
                if (lines[at].starts_with("0x")) {
                    if (begun) ++k;
                    begun = true, ++at;
                    continue;
                }
                if (!begun || k >= to || at + 1 >= lines.size()) break;
                AllocName n;
                n.module = image;
                n.name = lines[at];
                std::string_view where = lines[at + 1];
                at += 2;
                if (n.name == "??") continue;
                if (const size_t d = where.find(" (discriminator"); d != std::string_view::npos) where = where.substr(0, d);
                std::string_view file;
                u32 line = 0;
                if (split_srcline(where, &file, &line)) n.file = file, n.line = line;
                out[addrs[k]].push_back(std::move(n));
            }
#endif
        }
    }
    return out;
}

// The same, each address's innermost function alone.
std::unordered_map<u64, AllocName> alloc_names(std::string_view text, std::string* missing, const std::stop_token& stop) {
    std::unordered_map<u64, AllocName> out;
    for (auto& [at, chain] : alloc_chains(text, missing, stop)) out.emplace(at, std::move(chain.front()));
    return out;
}

// xctrace's export read, the frames it could not name (functions the
// linker folded into one) named by atos from their binaries, 500 at a time,
// there.
bool parse_xctrace_named(const std::shared_ptr<Remote>& remote, std::string_view text, const std::string& prefix, Profile* p, std::string* err,
                         const std::stop_token& stop, bool by_shell = false) {
    std::unordered_map<u64, XctraceName> names;
    for (const XctraceUnnamed& b : xctrace_unnamed(text, stop))
        for (size_t from = 0; from < b.addrs.size() && !stop.stop_requested(); from += 500) {
            const auto first = b.addrs.begin() + static_cast<std::ptrdiff_t>(from);
            const std::vector<u64> some(first, first + static_cast<std::ptrdiff_t>(std::min<size_t>(500, b.addrs.size() - from)));
            std::vector<std::string> atos = {"atos", "-o", b.binary, "-l", std::format("{:#x}", b.load)};
            for (const u64 a : some) atos.push_back(std::format("{:#x}", a));
            Run ar;
            std::string said, ignore;
            if (start(remote, atos, "", &ar, &ignore) && finish(ar, &said, &ignore, std::string::npos, stop) == 0) read_atos(said, some, &names);
        }
    return parse_xctrace(text, prefix, p, err, names.empty() ? nullptr : &names, stop, by_shell);
}

}  // namespace

std::unordered_map<u64, AllocName> addresses_named(std::string_view text, std::string* missing, std::stop_token stop) { return alloc_names(text, missing, stop); }
std::unordered_map<u64, std::vector<AllocName>> addresses_named_inlined(std::string_view text, std::string* missing, std::stop_token stop) { return alloc_chains(text, missing, stop); }

// The job is going away: no more waiting on anything. Read as a bool; what
// it runs and reads is given its token, and stops with it.
struct Quit {
    std::stop_source source;
    explicit operator bool() const { return source.stop_requested(); }
    std::stop_token token() const { return source.get_token(); }
};

std::string crash_said(std::string_view out, int status) {
    if (status == 0) return {};
    static constexpr struct {
        int number;
        std::string_view words, name;
    } kSignals[] = {{SIGABRT, "Aborted", "SIGABRT"},         {SIGABRT, "Abort trap", "SIGABRT"},
                    {SIGSEGV, "Segmentation fault", "SIGSEGV"}, {SIGBUS, "Bus error", "SIGBUS"},
                    {SIGFPE, "Floating point exception", "SIGFPE"}, {SIGILL, "Illegal instruction", "SIGILL"},
                    {SIGTRAP, "Trace/breakpoint trap", "SIGTRAP"}};
    std::string sig;
    for (const auto& s : kSignals)
        if (status == 128 + s.number) sig = s.name;
    // (Not known how it ended: only what a runtime says as it ends the program, near the end.)
    if (status < 0 && out.size() > 4096) out.remove_prefix(out.size() - 4096);
    std::string_view why;
    bool aborts = false;     // (what that says ends a program by a signal, never by a plain status)
    bool traceback = false;  // (Python's: its frames are indented, the line after them says what was raised)
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (traceback && !l.empty() && l[0] != ' ') why = l, traceback = aborts = false;
        else if (status > 0 && l.starts_with("Traceback (most recent call last)")) traceback = true;
        else if (l.starts_with("thread '") && l.find("panicked at") != std::string_view::npos) why = l, aborts = false;
        else if (l.starts_with("terminate called") || l.starts_with("libc++abi: terminating") || l.find("Assertion failed") != std::string_view::npos ||
                 (l.find("Assertion `") != std::string_view::npos && l.ends_with("failed.")))
            why = l, aborts = true;
        // (What a shell that ran it says: the words alone, or with the program's name and number before them.)
        const bool dumped = l.ends_with(" (core dumped)");
        if (dumped) l.remove_suffix(14);
        while (l.ends_with(' ')) l.remove_suffix(1);
        for (const auto& s : kSignals)
            if (sig.empty() && (l == s.words || (dumped && l.ends_with(s.words)))) sig = s.name;
    }
    if (sig.empty() && (why.empty() || (aborts && status > 0))) return {};
    std::string said = "The program crashed" + (sig.empty() ? std::string() : " (" + sig + ")") + " while it was recorded";
    if (!why.empty()) said += ": " + std::string(why.substr(0, 200));
    return said + (said.ends_with('.') ? "" : ".");
}

struct ProfileJob::Impl {
    mutable std::mutex mu;
    State state = kStarting;
    std::string status = "Starting", error;
    std::shared_ptr<Profile> result, held;
    std::string database;  // (GPU counters: the analysis database)
    std::string input;  // (the file the program reads as its stdin, on its machine: work() sets it)
    std::string trace, report;  // (a Python program's: VizTracer's trace; what the helper wrote)
    std::function<void()> notify;
    std::string (*check)(const std::string&) = nullptr;  // (ProfileRequest::check)
    std::chrono::steady_clock::time_point started{};
    bool recording = false;
    Run run;  // the recording, while it is under way (to stop it)
    std::atomic<bool> stop{false};
    Quit quit;
    std::atomic<bool> ended{false};  // the thread is done with everything
    std::jthread thread;

    void set(State s, std::string what) {
        if (s == kDone && check && result && !quit)  // (nobody has the profile before it is said to be done)
            if (const std::string said = check(result->program); !said.empty())
                for (Profile* p : {result.get(), held.get()})
                    if (p) p->note = p->note.empty() ? said : said + "; " + p->note;
        {
            std::lock_guard lock(mu);
            state = s;
            status = std::move(what);
        }
        if (notify) notify();
    }
    void fail(std::string why) {
        {
            std::lock_guard lock(mu);
            state = kFailed;
            error = std::move(why);
            status = "Failed";
        }
        if (notify) notify();
    }

    // A tool or a program run to its end, `what` said meanwhile, and its
    // exit status: none if it could not be started (*err says why). While it
    // is recording, Stop ends it as Ctrl-C would, and it then keeps what it
    // has; while what was recorded is read, its reader ending kills it. The
    // end of what it prints is kept. (reads: the file that is its stdin.)
    std::optional<int> run_tool(const std::shared_ptr<Remote>& remote, const std::vector<std::string>& argv, const std::string& cwd, State st, const std::string& what, std::string* out, std::string* err,
                                const std::vector<std::string>& env = {}, const std::string& reads = {}) {
        Run r;
        if (!start(remote, argv, cwd, &r, err, env, reads)) return std::nullopt;
        {
            std::lock_guard lock(mu);
            run = r;
            recording = st == kRecording;
            if (started == std::chrono::steady_clock::time_point{}) started = std::chrono::steady_clock::now();
        }
        set(st, what);
        if (stop) r.signal(SIGINT);
        const int code = finish(r, out, err, 64 * 1024, st == kRecording ? std::stop_token() : quit.token());
        std::lock_guard lock(mu);
        recording = false;
        return code;
    }
    // What it printed, and then what it wrote as errors.
    static std::string both(const std::string& out, const std::string& err) { return out.empty() ? err : out + (err.empty() ? "" : "\n" + err); }

    // Allocations: the program run with blit's sampler in front of its
    // allocator (here only), then what the sampler wrote, named.
    template <class Clean>
    void allocations(const ProfileRequest& req, std::shared_ptr<Profile> p, const std::string& there, const std::string& cwd, const std::string& dir, bool remote, Clean& clean) {
        if (remote) {
            clean();
            return fail("allocations are recorded on this machine only");
        }
        std::string err;
        const std::string lib = alloc_library(&err);
        if (lib.empty()) {
            clean();
            return fail(err);
        }
        std::vector<std::string> env = req.env;
        env.push_back(std::string(kAllocPreload) + "=" + lib);
        env.push_back("BLIT_ALLOC_OUT=" + dir + "/alloc.txt");
        std::vector<std::string> argv{there};
        argv.insert(argv.end(), req.args.begin(), req.args.end());
        std::string output, rec_err;
        if (!run_tool(nullptr, argv, cwd, kRecording, "Recording allocations", &output, &rec_err, env, input)) {
            clean();
            return fail(rec_err);
        }
        p->output = both(output, rec_err);
        set(kReading, "Reading the allocations");
        std::string text;
        bool wrote = false;
        if (FILE* f = std::fopen((dir + "/alloc.txt").c_str(), "rb")) {
            char buf[65536];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (512u << 20);) text.append(buf, n);
            std::fclose(f);
            wrote = !text.empty();
        }
        clean();
        if (quit) return fail("Stopped");
        if (!wrote) return fail("the program wrote no allocations (one the system protects, or signed to refuse it, cannot be given the sampler)");
        auto held_p = std::make_shared<Profile>(*p);
        std::string perr, missing;
        if (!parse_alloc(text, alloc_names(text, &missing, quit.token()), p.get(), held_p.get(), &perr, quit.token())) return fail(perr);
        // (In each one's heading: its stacks named only as far as dladdr could, which on a Mac
        // finds the program's own functions, and elsewhere only those it exports.)
#if defined(__APPLE__)
        constexpr const char* kLost = ", so no source lines; ";
#else
        constexpr const char* kLost = ", so no function names or source lines; ";
#endif
        if (!missing.empty())
            for (Profile* q : {p.get(), held_p.get()}) q->note = missing + kLost + q->note;
        p->kind = "allocations";
        held_p->kind = "held";
        p->backend = held_p->backend = "blit";  // (its own sampler, not the system's profiler)
        held_p->output.clear();
        p->finish();
        held_p->finish();
        {
            std::lock_guard lock(mu);
            result = std::move(p);
            held = std::move(held_p);
        }
        set(kDone, "Done");
    }

    // A Python program's: its time by Tachyon (Python 3.15 and later: its
    // profiling.sampling, writing pstats) or else py-spy (speedscope's
    // JSON, its children followed: a "uv run" too), and where neither can
    // (a Mac, where both need root; neither installed) by the standard
    // library's cProfile (every call timed: pstats); its memory by memray,
    // run then transformed into speedscope's JSON (the allocations that make
    // its high-water mark). Its waits, the objects it keeps and each line's
    // time by blit's own runner (req.python_helper), the last with
    // line_profiler; every call on a timeline by VizTracer. Run through a
    // shell there, in dir; then read.
    template <class Clean>
    void python(const ProfileRequest& req, std::shared_ptr<Profile> p, const std::string& host, const std::string& there, const std::string& cwd, const std::string& dir,
                const std::shared_ptr<Remote>& remote, Clean& clean) {
        const std::string where = host.empty() ? "" : " on " + host;
        const std::string prefix = host.empty() ? std::string() : remote_prefix(host);
        const char* const helped = req.kind == ProfileRequest::kPyLines ? "lines" : req.kind == ProfileRequest::kWaiting ? "waits" : req.kind == ProfileRequest::kPyObjects ? "objects" : nullptr;
        const bool memory = req.kind == ProfileRequest::kMemory, traced = req.kind == ProfileRequest::kPyTrace;
        if ((req.kind != ProfileRequest::kTime && !memory && !traced && !helped) || (helped && req.python_helper.empty())) {
            clean();
            return fail("a Python program's allocations and GPU are not recorded: its time, memory, waiting, lines, calls and objects are");
        }
        const auto q = [](const std::string& w) { return sh_quote(w); };
        const std::string py = req.python, freq = std::to_string(std::clamp<u32>(req.frequency, 1, 20000));
        // (Which Python it is not in is said for Install: said_not_installed.)
        const auto lacks = [&](const char* package) { return "{ echo \"" + std::string(package) + " is not installed in $(" + py + " -c 'import sys; print(sys.executable)')\" >&2; exit 127; }"; };
        std::string sh = sh_path_with_installs() + "\nout=\"$1\"; shift\n";
        for (const std::string& e : req.env) sh += "export " + q(e) + "\n";
        std::string trace_at;  // (VizTracer's file)
        if (traced) {
            std::string name = there.starts_with("-m ") ? there.substr(3) : there.substr(there.find_last_of('/') + 1);
            const std::time_t now = std::time(nullptr);
            std::tm local{};
            char when[40];
            ::localtime_r(&now, &local);
            std::strftime(when, sizeof when, "-%Y-%m-%d-%H%M%S", &local);
            const std::string kept = req.keep.empty() ? (cwd.empty() ? std::string(".") : cwd) + "/.blit/profiles/trace" : req.keep;
            trace_at = kept + "/" + name + when + ".json";
            sh += py + " -c 'import viztracer' 2>/dev/null || " + lacks("viztracer") + "\n"
                  "echo VizTracer > \"$out.tool\"\n"
                  "mkdir -p -- " + q(kept) + " || exit 1\n"
                  "exec " + py + " -m viztracer --quiet --ignore_frozen -o " + q(trace_at) + " \"$@\"\n";
        } else if (helped) {
            // (The runner written beside what it makes, and run in the program's place.)
            sh += "echo " + std::string(req.kind == ProfileRequest::kPyLines ? "line_profiler" : "blit") + " > \"$out.tool\"\n"
                  "cat > \"$out.py\" <<'BLIT_PYRUN_END'\n" + req.python_helper + "\nBLIT_PYRUN_END\n"
                  "export BLIT_PYRUN_ROOT=" + q(req.python_root) + "\n"
                  "exec " + py + " \"$out.py\" " + helped + " \"$out.json\" \"$@\"\n";
        } else if (memory)
            sh += "if " + py + " -c 'import memray' 2>/dev/null; then memory() { " + py + " -m memray \"$@\"; }\n"
                  "elif command -v memray >/dev/null 2>&1; then memory() { memray \"$@\"; }\n"
                  "else " + lacks("memray") + "; fi\n"
                  "echo memray > \"$out.tool\"\n"
                  "memory run -q -o \"$out.bin\" \"$@\"; code=$?\n"
                  "[ -f \"$out.bin\" ] && memory transform speedscope -f -o \"$out.json\" \"$out.bin\" >\"$out.said\" 2>&1\n"
                  "exit $code\n";
        else
            // (Tachyon and py-spy read the program's memory, which on a Mac only
            // root may: there cProfile, unless root. BLIT_PY_PROFILER=tachyon,
            // py-spy or cprofile chooses. py-spy records the native frames too
            // (a C extension's, between the Python ones) where it can: on
            // Linux, x86-64 and ARM64; never on a Mac. BLIT_PY_SPY_NATIVE=0
            // leaves them out.)
            sh += "tachyon=1; pyspy=1; [ \"$(uname)\" = Darwin ] && [ \"$(id -u)\" != 0 ] && tachyon= && pyspy=\n"
                  "native=; [ \"$(uname)\" = Linux ] && case $(uname -m) in x86_64|aarch64) native=--native ;; esac; [ \"${BLIT_PY_SPY_NATIVE:-1}\" = 0 ] && native=\n"
                  "case \"${BLIT_PY_PROFILER:-}\" in py-spy) tachyon= pyspy=1 ;; tachyon) tachyon=1 pyspy= ;; cprofile) tachyon= pyspy= ;; esac\n"
                  "if [ -n \"$tachyon\" ] && " + py + " -c 'import sys, profiling.sampling; sys.exit(sys.version_info < (3, 15))' 2>/dev/null; then\n"
                  "  echo Tachyon > \"$out.tool\"\n"
                  "  exec " + py + " -m profiling.sampling run -r " + freq + " --pstats -o \"$out.pstats\" \"$@\"\n"
                  "elif [ -n \"$pyspy\" ] && command -v py-spy >/dev/null 2>&1; then\n"
                  "  echo py-spy > \"$out.tool\"\n"
                  "  exec py-spy record --subprocesses $native -r " + freq + " --format speedscope -o \"$out.json\" -- " + py + " \"$@\"\n"
                  "else\n"
                  "  echo cProfile > \"$out.tool\"\n"
                  "  exec " + py + " -m cProfile -o \"$out.pstats\" \"$@\"\n"
                  "fi\n";
        std::vector<std::string> argv{"/bin/sh", "-c", sh, "sh", dir + "/profile"};
        if (there.starts_with("-m ")) argv.insert(argv.end(), {"-m", there.substr(3)});
        else argv.push_back(there);
        argv.insert(argv.end(), req.args.begin(), req.args.end());
        std::string output, rec_err;
        const std::optional<int> ran = run_tool(remote, argv, cwd, kRecording, std::string(memory ? "Recording its memory" : "Recording") + where, &output, &rec_err, {}, input);
        if (!ran) {
            clean();
            return fail(rec_err);
        }
        const int code = *ran;
        p->output = both(output, rec_err);
        if (quit) {
            clean();
            return fail("Stopped");
        }
        if (code == 127 && p->output.find("profiling.sampling") == std::string::npos) {
            clean();
            missing_note(said_not_installed(p->output), host);
            const std::string not_there = ", which is not installed on " + machine_name(host);
            return fail(memory ? "a Python program's memory is recorded by memray" + not_there
                        : traced ? "a Python program's calls are traced by VizTracer" + not_there
                        : req.kind == ProfileRequest::kPyLines && p->output.find("line_profiler is not installed") != std::string::npos
                            ? "each line's time is measured by line_profiler" + not_there
                               : "the program's Python could not be run" + where);
        }
        // Which tool wrote what: its file read (there, through the agent).
        std::string tool, ignore;
        {
            Run t;
            if (start(remote, {"cat", dir + "/profile.tool"}, "", &t, &ignore)) finish(t, &tool, &ignore, std::string::npos, quit.token());
            tool = last_line(tool);
        }
        if (traced) {  // (not read here: the Trace tab reads it where it is)
            clean();
            Run t;
            if (!start(remote, {"test", "-s", trace_at}, "", &t, &ignore) || finish(t, nullptr, nullptr, std::string::npos, quit.token()) != 0)
                return fail("VizTracer wrote no trace" + where + (last_line(p->output).empty() ? std::string() : ": " + last_line(p->output)));
            {
                std::lock_guard lock(mu);
                trace = prefix + trace_at;
            }
            return set(kDone, "Done");
        }
        const std::string file = dir + (tool == "Tachyon" || tool == "cProfile" ? "/profile.pstats" : "/profile.json");
        set(kReading, "Reading what " + (tool.empty() ? std::string("it") : tool) + " recorded" + where);
        if (helped && req.kind != ProfileRequest::kPyLines) {  // (what the runner wrote, kept as it is for the report)
            Run t;
            std::string said;
            if (start(remote, {"cat", file}, "", &t, &ignore)) finish(t, &said, &ignore, std::string::npos, quit.token());
            if (said.empty()) {
                clean();
                return fail("the program ended before what it did could be written" + where + (last_line(p->output).empty() ? std::string() : ": " + last_line(p->output)));
            }
            std::lock_guard lock(mu);
            report = std::move(said);
        }
        if (req.kind == ProfileRequest::kPyObjects) {
            clean();
            return set(kDone, "Done");
        }
        Profile got;
        std::string why;
        const bool ok = req.reader && req.reader(prefix + file, quit.token(), &got, &why);
        if (!ok && memory) {  // (why memray could not transform it)
            Run t;
            std::string said;
            if (start(remote, {"cat", dir + "/profile.said"}, "", &t, &ignore)) finish(t, &said, &ignore, std::string::npos, quit.token());
            if (!last_line(said).empty()) why = last_line(said);
        }
        clean();
        if (quit) return fail("Stopped");
        if (!ok) return fail((tool.empty() ? std::string("the profiler") : tool) + " recorded nothing that could be read" + where + (why.empty() ? std::string() : ": " + why) +
                             (code != 0 ? " (it ended with " + std::to_string(code) + ")" : std::string()));
        got.program = p->program;
        got.args = p->args;
        got.host = host;
        got.when = p->when;
        got.output = p->output;
        got.backend = tool;
        got.kind = memory ? "memory" : req.kind == ProfileRequest::kWaiting ? "waiting" : "time";
#ifdef __APPLE__
        constexpr bool mac = true;
#else
        constexpr bool mac = false;
#endif
        if (tool == "cProfile" && got.note.empty())  // (what it is, and what would sample instead)
            got.note = host.empty() && mac ? "cProfile: every call timed, so calls cost more than they do (py-spy samples instead, as root on a Mac: BLIT_PY_PROFILER=py-spy)"
                                                : "cProfile: every call timed, so calls cost more than they do (py-spy samples instead: uv tool install py-spy)";
        auto res = std::make_shared<Profile>(std::move(got));
        res->finish();
        {
            std::lock_guard lock(mu);
            result = std::move(res);
        }
        set(kDone, "Done");
    }

    // A MATLAB run configuration's: its statement run by `matlab -batch`
    // under MATLAB's own profiler (profile on, the statement, profile off),
    // what it timed written by blit_profile (a function blit writes and puts
    // on MATLABPATH, appplots.cpp) and read: each function's time, its
    // callers', and each line's.
    template <class Clean>
    void matlab(const ProfileRequest& req, std::shared_ptr<Profile> p, const std::string& there, const std::string& cwd, const std::string& dir,
                const std::shared_ptr<Remote>& remote, Clean& clean) {
        if (remote) {
            clean();
            return fail("MATLAB's profiler records a run on this machine (blit_profile is written here)");
        }
        if (req.kind != ProfileRequest::kTime) {
            clean();
            return fail("MATLAB's profiler records a MATLAB program's time");
        }
        const auto q = [](const std::string& w) { return sh_quote(w); };
        auto m_quote = [](const std::string& v) {  // (a MATLAB string)
            std::string out = "'";
            for (const char c : v) out += c == '\'' ? std::string("''") : std::string(1, c);
            return out + "'";
        };
        const std::string file = dir + "/profile.json";
        std::string statement(req.matlab);
        while (!statement.empty() && (statement.back() == ' ' || statement.back() == ';' || statement.back() == ',')) statement.pop_back();
        const std::string m = "profile on; " + statement + "; profile off; blit_profile(" + m_quote(file) + ")";
        std::string sh;
        for (const std::string& e : req.env) sh += "export " + q(e) + "\n";
        sh += "exec \"$@\"\n";
        std::vector<std::string> argv{"/bin/sh", "-c", sh, "sh", there, "-batch", m};
        for (size_t k = 0; k < req.args.size(); ++k) {  // (its own -batch and statement left out: the one above is run)
            if (req.args[k] == "-batch") {
                ++k;
                continue;
            }
            argv.push_back(req.args[k]);
        }
        std::string output, rec_err;
        const std::optional<int> ran = run_tool(remote, argv, cwd, kRecording, "Recording, with MATLAB's profiler", &output, &rec_err);
        if (!ran) {
            clean();
            return fail(rec_err);
        }
        const int code = *ran;
        p->output = both(output, rec_err);
        if (quit) {
            clean();
            return fail("Stopped");
        }
        set(kReading, "Reading what MATLAB's profiler timed");
        Profile got;
        std::string why;
        const bool ok = req.reader && req.reader(file, quit.token(), &got, &why);
        clean();
        if (quit) return fail("Stopped");
        if (!ok) {
            const std::string said = last_line(p->output);
            return fail("MATLAB's profiler timed nothing that could be read" + (code != 0 ? " (MATLAB ended with " + std::to_string(code) + (said.empty() ? std::string() : ": " + said) + ")" : why.empty() ? std::string() : ": " + why));
        }
        got.program = statement;  // (what was run: MATLAB's own program is the same for every one)
        got.when = p->when;
        got.output = p->output;
        got.kind = "time";
        auto res = std::make_shared<Profile>(std::move(got));
        res->finish();
        {
            std::lock_guard lock(mu);
            result = std::move(res);
        }
        set(kDone, "Done");
    }

    // The GPU's (a program with HIP's code in it): rocprofv3 or
    // rocprof-compute run on the program's machine, what they make kept
    // beside the project there (.blit/profiles/gpu), then read.
    void gpu(const ProfileRequest& req, std::shared_ptr<Profile> p, const std::string& host, const std::string& there, const std::string& cwd,
             const std::shared_ptr<Remote>& remote) {
        const std::string where = host.empty() ? "" : " on " + host;
        const std::string prefix = host.empty() ? std::string() : remote_prefix(host);
        auto engine = [&](std::string_view key) -> std::vector<std::string> {
            for (const std::string_view k : {key, key == "analyze" ? std::string_view("rocprof_compute") : key})
                if (auto it = req.engines.find(std::string(k)); it != req.engines.end() && !it->second.empty()) return it->second;
            return {key == "rocprofv3" ? "rocprofv3" : "rocprof-compute"};
        };
        // Its name: the program's, and when ("saxpy-2026-12-01-142233"),
        // as rocprof-compute's names may be (letters, digits, _ and -).
        std::string name(base_name(there));
        for (char& c : name)
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '_';
        {
            const std::time_t now = std::time(nullptr);
            std::tm local{};
            ::localtime_r(&now, &local);
            char when[32];
            std::strftime(when, sizeof when, "-%Y-%m-%d-%H%M%S", &local);
            name += when;
        }
        const std::string dir = req.keep.empty() ? cwd + "/.blit/profiles/gpu" : req.keep;
        {
            Run mk;
            std::string out, err;
            if (!start(remote, {"mkdir", "-p", "--", dir}, "", &mk, &err) || finish(mk, &out, &err) != 0)
                return fail("cannot make " + dir + where + (err.empty() ? std::string() : ": " + last_line(err)));
        }
        // (rocprofv3's .rocprofv3/ of its own, made in the folder the program
        // runs in: taken away again when this made it, however it ends.)
        struct Tidy {
            std::function<void()> fn;
            ~Tidy() {
                if (fn) fn();
            }
        } tidy;
        {
            Run look;
            std::string out, err;
            if (start(remote, {"/bin/sh", "-c", "[ -e \"$1/.rocprofv3\" ]", "sh", cwd}, "", &look, &err) && finish(look, &out, &err) == 1)
                tidy.fn = [remote, cwd] {
                    Run rm;
                    std::string o, e;
                    if (start(remote, {"rm", "-rf", "--", cwd + "/.rocprofv3"}, "", &rm, &e)) finish(rm, &o, &e);
                };
        }
        // What runs the program (in its environment) after a tool's own words.
        std::vector<std::string> program{"--"};
        if (!req.env.empty()) {
            program.push_back("env");
            program.insert(program.end(), req.env.begin(), req.env.end());
        }
        program.push_back(there);
        program.insert(program.end(), req.args.begin(), req.args.end());
        if (!input.empty()) {  // (given to the program itself: rocprof-compute runs it once for each pass)
            const std::vector<std::string> reads = reading_from(input, {program.begin() + 1, program.end()});
            program.assign(1, "--");
            program.insert(program.end(), reads.begin(), reads.end());
        }

        // (Through a shell that has ROCm's own folder after the PATH, where
        // ROCm puts its tools, which a PATH may not have. rocprof-compute's:
        // see rocm_tool_shell.)
        const bool compute = req.kind == ProfileRequest::kGpuCounters;
        std::string tool;  // (the one run last)
        auto run_rocm = [&](std::vector<std::string> argv, const std::string& in, State st, const std::string& what, std::string* out, std::string* err) {
            tool = argv[0];
            argv.insert(argv.begin(), {"/bin/sh", "-c", rocm_tool_shell(compute), "sh"});
            return run_tool(remote, argv, in, st, what + where, out, err);
        };
        auto gone = [&](std::optional<int> code, const std::string& err) {
            if (!code) return fail(err), true;
            if (*code == 127) {
                const std::string missing = shell_not_found(err);
                return fail(not_installed(missing.empty() ? tool : missing, host) + " (nor in /opt/rocm/bin)"), true;
            }
            if (*code < 0) return fail(err.empty() ? remote_error(req.program) : err), true;
            if (quit) return fail("Stopped"), true;
            return false;
        };
        // The first file a tool made in dir (or a folder in it) whose name is name + suffix.
        auto made = [&](const std::string& suffix) {
            Run r;
            std::string out, ignore;
            if (!start(remote, {"/bin/sh", "-c", "for f in \"$1\"/\"$2\"*\"$3\" \"$1\"/*/\"$2\"*\"$3\"; do [ -f \"$f\" ] && echo \"$f\" && break; done", "sh", dir, name, suffix}, "",
                       &r, &ignore))
                return std::string();
            finish(r, &out, &ignore);
            return last_line(out);
        };

        if (req.kind == ProfileRequest::kGpuCounters) {
            // rocprof-compute: its profile step (the program run once for
            // each pass of counters, and its roofline measured), then
            // analyze, whose database the Compute tab shows. The workload's
            // folder stays, for comparing runs.
            const std::string workload = dir + "/" + name + "/workload";
            std::string out, err;
            // (Only its analysis needs its Python packages, and says so before
            // it looks for the workload: asked first, not after minutes of
            // profiling. This one is not there yet.)
            std::vector<std::string> argv = engine("analyze");
            argv.insert(argv.end(), {"analyze", "-p", workload});
            std::optional<int> code = run_rocm(argv, dir, kRecording, "Looking for rocprof-compute", &out, &err);
            if (gone(code, err)) return;
            if (code != 0 && rocprof_compute_python_missing(both(out, err))) return fail(rocprof_compute_python_text(both(out, err), host));
            argv = engine("rocprof_compute");
            argv.insert(argv.end(), {"profile", "--output-directory", workload});
            argv.insert(argv.end(), program.begin(), program.end());
            out.clear(), err.clear();
            code = run_rocm(argv, cwd, kRecording, "Profiling the GPU's counters", &out, &err);
            if (gone(code, err)) return;
            p->output = both(out, err);
            if (code != 0 && stop) return fail("Stopped before rocprof-compute had all its counters");
            if (code != 0) return fail("rocprof-compute could not profile it" + where + compute_errors(p->output));
            argv = engine("analyze");
            argv.insert(argv.end(), {"analyze", "-p", workload, "--output-format", "db", "--output-name", name});
            out.clear(), err.clear();
            code = run_rocm(argv, dir, kReading, "Analyzing the counters", &out, &err);
            if (gone(code, err)) return;
            const std::string db = made(".db");
            if (code != 0 && rocprof_compute_python_missing(both(out, err))) return fail(rocprof_compute_python_text(both(out, err), host));
            if (code != 0 || db.empty()) return fail("rocprof-compute could not analyze it" + where + compute_errors(both(out, err)));
            {
                std::lock_guard lock(mu);
                database = prefix + db;
            }
            set(kDone, "Done");
            return;
        }

        std::string out, err, suffix;
        if (req.kind == ProfileRequest::kGpuTrace) {
            // Each HIP call, kernel dispatch, memory copy and marker, as rocpd.
            std::vector<std::string> argv = engine("rocprofv3");
            argv.insert(argv.end(), {"--runtime-trace", "--kernel-trace", "--memory-copy-trace", "--marker-trace", "--output-format", "rocpd", "-d", dir, "-o", name});
            argv.insert(argv.end(), program.begin(), program.end());
            const std::optional<int> code = run_rocm(argv, cwd, kRecording, "Tracing the GPU", &out, &err);
            if (gone(code, err)) return;
            suffix = "_results.db";
        } else {
            // The PCs sampled: stochastically (MI300's) where the GPU can,
            // else by host traps (MI200's); the kernels traced too, for the
            // names of the kernels the samples were in. An older rocprofv3
            // wants PC sampling's beta switch, a later one may not know it.
            struct Way {
                const char *method, *unit, *interval;
            };
            // (Every 65536 cycles: on an MI300X, 1048576 left a run of a
            // millisecond with 20 samples, and 16384 and less lose samples,
            // unsaid, as the hardware's buffer fills.)
            constexpr Way kWays[] = {{"stochastic", "cycles", "65536"}, {"host_trap", "time", "1"}};
            bool beta = true;
            std::string refused;
            for (size_t w = 0; w < std::size(kWays); ++w) {
                std::vector<std::string> argv = engine("rocprofv3");
                argv.push_back("--kernel-trace");
                if (beta) argv.push_back("--pc-sampling-beta-enabled");
                argv.insert(argv.end(), {"--pc-sampling-method", kWays[w].method, "--pc-sampling-unit", kWays[w].unit, "--pc-sampling-interval", kWays[w].interval,
                                         "--output-format", "csv", "-d", dir, "-o", name});
                argv.insert(argv.end(), program.begin(), program.end());
                out.clear(), err.clear();
                const std::optional<int> code = run_rocm(argv, cwd, kRecording, "Sampling the GPU's PCs", &out, &err);
                if (gone(code, err)) return;
                const std::string all = both(out, err);
                if (beta && all.find("pc-sampling-beta-enabled") != std::string::npos && all.find("unrecognized") != std::string::npos) {
                    beta = false;
                    --w;
                    continue;
                }
                if (code != 0 && all.find("not supported") != std::string::npos) {
                    if (refused.empty()) refused = last_line(err.empty() ? out : err);
                    continue;
                }
                refused.clear();
                suffix = std::string("_pc_sampling_") + kWays[w].method + ".csv";
                break;
            }
            if (suffix.empty()) {
                p->output = both(out, err);
                if (const size_t at = refused.find("] "); at != std::string::npos) refused = refused.substr(at + 2);  // (glog's "E1201 18:41:27.62 ... tool.cpp:2508] ")
                return fail("rocprofv3 cannot sample the PCs of the GPU" + where + ": " + refused);
            }
        }
        p->output = both(out, err);
        const std::string file = made(suffix);
        if (file.empty()) {
            // (No samples, no file: a run whose kernels were over before the first one.)
            if (req.kind != ProfileRequest::kGpuTrace && !made("_kernel_trace.csv").empty())
                return fail("The kernels ran" + where + ", for too short a time to be sampled: give the program more work (or trace it, which times every kernel however short)");
            const std::string why = last_said(err);
            return fail("rocprofv3 recorded nothing" + where + (why.empty() ? std::string() : ": " + why));
        }
        set(kReading, "Reading what rocprofv3 recorded" + where);
        Profile q;
        q.program = prefix + there;  // (the kernels' module)
        std::string why;
        const bool ok = req.reader && req.reader(prefix + file, quit.token(), &q, &why);
        if (quit) return fail("Stopped");
        if (!ok) return fail("cannot read what rocprofv3 recorded" + where + ": " + why);
        q.program = prefix + there;
        q.args = p->args;
        q.host = host;
        q.when = p->when;
        q.output = p->output;
        auto r = std::make_shared<Profile>(std::move(q));
        r->finish();
        {
            std::lock_guard lock(mu);
            result = std::move(r);
        }
        set(kDone, "Done");
    }

    // What rocprof-compute said went wrong (its ERROR lines, and the
    // warnings that say why: "gfx1100 is currently NOT supported"), its
    // colours taken out; else its last line.
    static std::string compute_errors(const std::string& text) {
        std::string out, last;
        for (size_t at = 0; at < text.size();) {
            size_t nl = text.find('\n', at);
            if (nl == std::string::npos) nl = text.size();
            std::string l = without_escapes(std::string_view(text).substr(at, nl - at), true);
            at = nl + 1;
            const size_t a = l.find_first_not_of(" \t");
            if (a == std::string::npos) continue;
            l = l.substr(a);
            last = l;
            for (const char* word : {"ERROR ", "WARNING "})
                if (l.starts_with(word) && (word[0] == 'E' || l.find("NOT supported") != std::string::npos)) {
                    l = l.substr(std::strlen(word));
                    while (!l.empty() && l.back() == ' ') l.pop_back();
                    out += (out.empty() ? "" : "; ") + l;
                }
        }
        if (out.empty()) out = last;
        return out.empty() ? std::string() : ": " + out;
    }

    void work(const ProfileRequest& req) {
        // Where it runs, and with which profiler.
        std::string host, there = req.program, cwd = req.cwd;
        std::shared_ptr<Remote> remote;
        std::string system;
        if (split_remote(req.program, &host, &there)) {
            set(kStarting, "Connecting to " + host);
            remote = remote_for(req.program, &there, kRemoteWaitMs, quit.token());
            if (!remote) return fail(remote_error(req.program));
            system = remote->system();
            std::string h2;
            if (!cwd.empty() && !split_remote(cwd, &h2, &cwd)) cwd.clear();
        } else {
#if defined(__APPLE__)
            system = "Darwin";
#else
            system = "Linux";
#endif
        }
        input = req.pid || !req.matlab.empty() ? std::string() : req.input;
        if (!input.empty()) {
            std::string on, file = input;
            const bool far = split_remote(input, &on, &file);
            if (far != (remote != nullptr) || (far && on != host)) return fail("The input file has to be on the program's own machine: " + input);
            input = file;
            Run look;
            std::string out, err;
            if (!start(remote, {"/bin/sh", "-c", "[ -f \"$1\" ] && [ -r \"$1\" ]", "sh", input}, "", &look, &err)) return fail(err);
            if (finish(look, &out, &err, std::string::npos, quit.token()) != 0) return fail("cannot read the input file " + input + (host.empty() ? std::string() : " on " + host));
        }
        if (cwd.empty()) {
            const size_t slash = there.find_last_of('/');
            cwd = slash == std::string::npos || slash == 0 ? "/" : there.substr(0, slash);
        }
        if (windows_system(system) && req.python.empty())
            return fail("blit profiles with perf on Linux and with Instruments on a Mac: " + host + " is a Windows machine, which has neither");
        const std::string tool = profiler_for(system);
        const std::string where = host.empty() ? "" : " on " + host;
        auto p = std::make_shared<Profile>();
        p->program = there;
        for (const std::string& a : req.args) p->args += (p->args.empty() ? "" : " ") + a;
        if (!input.empty()) p->args += (p->args.empty() ? "< " : " < ") + input.substr(input.find_last_of('/') + 1);
        p->backend = req.gpu() ? std::string(req.kind == ProfileRequest::kGpuCounters ? "rocprof-compute" : "rocprofv3") : tool;
        p->host = host;
        {
            const std::time_t now = std::time(nullptr);
            char when[32];
            std::tm local{};
            ::localtime_r(&now, &local);
            std::strftime(when, sizeof when, "%H:%M:%S", &local);
            p->when = when;
        }
        if (req.pid && (req.gpu() || req.kind == ProfileRequest::kAllocations))
            return fail("A running program's time, memory or waiting can be recorded; its allocations and GPU only from its start");
        if (req.gpu()) return gpu(req, p, host, there, cwd, remote);

        // What perf may record there for a user who is not root, as
        // kernel.perf_event_paranoid says: at 2 (most systems' own) their own
        // programs in user space, which is what a time or memory profile
        // records; at 3 and 4 (Debian's and Ubuntu's) nothing; a waiting
        // profile reads the scheduler's events, which need 1 or lower.
        if (tool == "perf" && req.python.empty()) {
            std::string setting = "/proc/sys/kernel/perf_event_paranoid";
            if (const char* f = std::getenv("BLIT_PERF_PARANOID"); f && *f) setting = f;  // (the tests: a file standing in for it, as BLIT_USB_ROOT for sysfs)
            Run pr;
            std::string out, ignore;
            if (start(remote, {"/bin/sh", "-c", "cat \"$1\" 2>/dev/null; id -u", "sh", setting}, "", &pr, &ignore) && finish(pr, &out, &ignore, std::string::npos, quit.token()) == 0) {
                const size_t nl = out.find('\n');
                const bool known = nl != std::string::npos && nl > 0;
                const int level = known ? std::atoi(out.c_str()) : 0, uid = known ? std::atoi(out.c_str() + nl + 1) : 0;
                const int most = req.kind == ProfileRequest::kWaiting ? 1 : 2;
                if (known && uid != 0 && level > most) {
                    const std::string set = " (sudo sysctl kernel.perf_event_paranoid=" + std::to_string(most) + ", and a file in /etc/sysctl.d to keep it)";
                    if (req.kind == ProfileRequest::kWaiting)
                        return fail("A waiting profile needs kernel.perf_event_paranoid at 1 or lower, and it is " + std::to_string(level) + " on " + machine_name(host) + set);
                    return fail("perf may not record a user's programs on " + machine_name(host) + ": kernel.perf_event_paranoid is " + std::to_string(level) +
                                " there, and 2 or lower lets it" + set);
                }
            }
        }

        // A folder for what is recorded.
        std::string dir;
        if (remote) {
            Run mk;
            std::string out, err;
            if (!start(remote, {"/bin/sh", "-c", "mktemp -d \"${TMPDIR:-/tmp}/blit-profile.XXXXXX\""}, "", &mk, &err)) return fail(err);
            if (finish(mk, &out, &err) != 0) return fail("cannot make a folder" + where + ": " + last_line(err));
            dir = last_line(out);
        } else {
            const char* tmp = std::getenv("TMPDIR");
            std::string t = std::string(tmp && *tmp ? tmp : "/tmp");
            while (t.size() > 1 && t.back() == '/') t.pop_back();
            t += "/blit-profile.XXXXXX";
            if (!::mkdtemp(t.data())) return fail("cannot make a folder for the recording");
            dir = t;
        }
        auto clean = [&] {
            if (dir.empty()) return;
            if (remote) {
                Run rm;
                std::string ignore;
                if (start(remote, {"rm", "-rf", "--", dir}, "", &rm, &ignore)) finish(rm, nullptr, nullptr);
            } else {
                std::error_code ec;
                std::filesystem::remove_all(dir, ec);
            }
        };

        if (!req.matlab.empty()) return matlab(req, p, there, cwd, dir, remote, clean);
        if (!req.python.empty()) return python(req, p, host, there, cwd, dir, remote, clean);
        if (req.kind == ProfileRequest::kAllocations) return allocations(req, p, there, cwd, dir, remote != nullptr, clean);

        // Record.
        // (xctrace's --target-stdin, a file or its own, never tells the
        // program that its input ended, so one that reads all of it never
        // does either: a shell xctrace starts gives it the file, and becomes
        // the program, the same process, which is what is recorded.)
        const bool by_shell = tool == "xctrace" && !req.pid && !input.empty();
        const std::string given = by_shell ? std::string() : input;  // (what the profiler itself is to read, and the program from it)
        std::vector<std::string> argv, dyld;
        const std::string freq = std::to_string(std::clamp<u32>(req.frequency, 1, 20000));
        if (tool == "perf") {
            // Time: samples at a frequency. Memory: every page fault (where
            // memory is first touched). Waiting: every context switch, and
            // the switches themselves (when each thread ran again). Time and
            // memory in user space only (--all-user): the program's own, and
            // all that a user may record at kernel.perf_event_paranoid 2.
            if (req.kind == ProfileRequest::kMemory) argv = {"perf", "record", "-e", "page-faults", "-c", "1", "--all-user", "-g", "--user-callchains", "-o", dir + "/perf.data"};
            else if (req.kind == ProfileRequest::kWaiting) argv = {"perf", "record", "-e", "context-switches", "-c", "1", "--switch-events", "-g", "--user-callchains", "-o", dir + "/perf.data"};
            else argv = {"perf", "record", "-F", freq, "--all-user", "--sample-cpu", "-g", "--user-callchains", "-o", dir + "/perf.data"};
            if (req.dwarf) argv.insert(std::ranges::find(argv, std::string("-g")), {"--call-graph", "dwarf"});

        } else {
            // (The two besides the Time Profiler trace the kernel, as it
            // does: neither needs Developer Mode, as Allocations would.)
            argv = kXctraceRecord;
            const char* what = req.kind == ProfileRequest::kMemory ? "Virtual Memory Trace" : req.kind == ProfileRequest::kWaiting ? "System Call Trace" : nullptr;
            if (what) argv.insert(argv.end(), {"record", "--instrument", what});
            else argv.insert(argv.end(), {"record", "--template", "Time Profiler"});
            argv.insert(argv.end(), {"--no-prompt", "--output", dir + "/profile.trace"});
            if (!req.pid) {
                argv.insert(argv.end(), {"--target-stdout", "-"});
                for (const std::string& e : req.env) {
                    if (by_shell && e.starts_with("DYLD_")) dyld.push_back(e);
                    else argv.insert(argv.end(), {"--env", e});
                }
                argv.push_back("--launch");
            }
        }
        if (req.pid) {  // (a process already running: from now until stopped, or it ends)
            argv.insert(argv.end(), {tool == "perf" ? "-p" : "--attach", std::to_string(req.pid)});
        } else {
            argv.push_back("--");
#if defined(__linux__)
            // Memory here: the program without transparent huge pages (a fault
            // of one would count as a single page). Through this blit, which
            // turns them off for perf and so for the program it starts:
            // between the two, blit's own start would be recorded as well.
            if (tool == "perf" && req.kind == ProfileRequest::kMemory && !remote) argv.insert(argv.begin(), {program_path(), "--exec-without-huge-pages"});
#endif
            // (A Python program, recorded natively: Python 3.12's perf
            // support on, so its functions are frames of the native stacks,
            // run.py:main above the eval loop. Older Pythons ignore it.)
            const std::string base = there.substr(there.find_last_of('/') + 1);
            const bool python = tool == "perf" && base.starts_with("python");
            if (tool == "perf" && (!req.env.empty() || python)) {  // (through env, which perf follows into the program)
                argv.push_back("env");
                argv.insert(argv.end(), req.env.begin(), req.env.end());
                if (python) argv.push_back("PYTHONPERFSUPPORT=1");
            }
            std::vector<std::string> program{there};
            program.insert(program.end(), req.args.begin(), req.args.end());
            if (by_shell) program = reading_from(input, program, dyld);
            argv.insert(argv.end(), program.begin(), program.end());
        }
        std::string output, rec_err;
        int recorded = 0;  // (the recording's status: perf's is the program's own)
        for (int attempt = 0; attempt < 3; ++attempt) {
            output.clear();
            rec_err.clear();
            const std::optional<int> ran = run_tool(remote, argv, cwd, kRecording, "Recording" + where, &output, &rec_err, {}, given);
            const bool none = ran && *ran == 127 && remote && !given.empty() && rec_err.find(tool + ": ") != std::string::npos;  // (the shell that gives it its input says so)
            if (!ran || none) {
                clean();
                return fail(rec_err.find("No such file") != std::string::npos || rec_err.find("not found") != std::string::npos
                                ? not_installed(tool, host)
                                : rec_err);
            }
            const int code = recorded = *ran;
            // An older perf has no --user-callchains, or no --all-user: once
            // more without the one it does not know.
            bool again = false;
            for (const char* option : {"--user-callchains", "--all-user"})
                if (tool == "perf" && rec_err.find(option + 2) != std::string::npos && std::ranges::find(argv, std::string(option)) != argv.end()) {
                    std::erase(argv, std::string(option));
                    again = true;
                }
            if (again) continue;
            if (code == 127 || (code < 0 && rec_err.empty())) {
                clean();
                return fail(code < 0 ? remote_error(req.program) : not_installed(tool, host));
            }
            break;
        }
        // perf and xctrace say how the recording went on the error stream;
        // the program's own output is in both. Keep it for the profile.
        p->output = both(output, rec_err);

        // Read it.
        set(kReading, "Reading the recording" + where);
        std::vector<std::string> read;
        u64 page = 4096;  // (perf's page faults: a page's bytes each, as the machine has them)
        bool huge = false;  // (another machine's program had transparent huge pages: a fault of one counted as a page)
        if (tool == "perf") {
            // (Time: where each thread ran too, the CPU each sample was on.)
            read = {"perf", "script", "-i", dir + "/perf.data", "-F", req.kind == ProfileRequest::kTime ? "comm,tid,cpu,time,period,ip,sym,symoff,dso,srcline" : "comm,tid,time,period,ip,sym,symoff,dso,srcline", "--full-source-path"};
            if (req.kind == ProfileRequest::kWaiting) read.push_back("--show-switch-events");
            if (req.kind == ProfileRequest::kMemory) {
                page = page_bytes(remote, &huge, quit.token());
                huge = huge && remote;  // (here it is run without them)
            }
        } else {
            const char* table = req.kind == ProfileRequest::kMemory ? "virtual-memory" : req.kind == ProfileRequest::kWaiting ? "syscall" : "time-profile";
            read = kXctrace;
            read.insert(read.end(), {"export", "--input", dir + "/profile.trace", "--xpath", "/trace-toc/run[@number=\"1\"]/data/table[@schema=\"" + std::string(table) + "\"]"});
        }
        Run r;
        std::string text, err;
        if (quit) {
            clean();
            return fail("Stopped");
        }
        // (perf's text, which a long recording with stacks makes gigabytes
        // of, is written to a file as it comes and read from there, mapped:
        // not held in memory, nor copied.)
        int fd = -1, code = 0;
        if (tool == "perf") {
            if (!perf_script_to_file(remote, read, cwd, &err, &fd, &code, quit.token())) {
                clean();
                return fail(err);
            }
        } else {
            if (!start(remote, read, cwd, &r, &err)) {
                clean();
                return fail(err);
            }
            code = finish(r, &text, &err, std::string::npos, quit.token());
        }
        clean();
        std::optional<Mapped> mapped;
        if (fd >= 0) {
            mapped.emplace(fd);
            ::close(fd);  // (the mapping stays)
        }
        const std::string_view said = mapped ? mapped->text() : std::string_view(text);
        if (quit) return fail("Stopped");
        if (code != 0 && said.empty()) {
            const std::string why = last_line(rec_err.empty() ? err : rec_err);
            return fail(tool + " could not record it" + (why.empty() ? std::string() : ": " + why));
        }
        const std::unordered_map<std::string, std::string> lines = tool == "perf" ? perf_lines_found(said, remote, quit.token()) : std::unordered_map<std::string, std::string>{};
        const std::string prefix = host.empty() ? std::string() : remote_prefix(host);
        std::string perr;
        bool ok;
        if (tool != "perf") {
            ok = parse_xctrace_named(remote, text, prefix, p.get(), &perr, quit.token(), by_shell);
        } else if (req.kind == ProfileRequest::kWaiting) {
            ok = parse_perf_script(perf_waits_as_samples(said, quit.token()), prefix, p.get(), &perr, 1, &lines, quit.token());
            if (!ok) perr = "perf saw no waits: off-CPU stacks need kernel.perf_event_paranoid at 1 or lower";
        } else {
            ok = parse_perf_script(said, prefix, p.get(), &perr, req.kind == ProfileRequest::kMemory ? page : 1, &lines, quit.token());
            if (ok && req.kind == ProfileRequest::kMemory) p->unit = "bytes";
            if (ok && huge) p->note = "Transparent huge pages are always on there: a fault of a huge page counts as one page.";
            // (Frame pointers walked through code built without them: the
            // flame graph a row of leaves, its totals wrong. Said, with what to do.)
            if (ok && !req.dwarf && stacks_cut(*p))
                p->note = "Most stacks are cut short: the program (or its libraries) was built without frame pointers, so the totals are not to be trusted. "
                          "Record again with DWARF stacks (d in the Profile tab, then r), or build with -fno-omit-frame-pointer." + (p->note.empty() ? std::string() : " " + p->note);
        }
        if (quit) return fail("Stopped");
        p->kind = req.kind == ProfileRequest::kMemory ? "memory" : req.kind == ProfileRequest::kWaiting ? "waiting" : "time";
        if (!ok) {
            const std::string why = last_line(rec_err);
            return fail(perr + (why.empty() ? std::string() : " (" + why + ")"));
        }
        if (!host.empty()) p->program = remote_prefix(host) + there;
        // (A program that crashed as it was recorded is not a profile like
        // another: how it ended, and its last words, said first.)
        if (const std::string how = stop ? std::string() : crash_said(p->output, tool == "perf" ? recorded : -1); !how.empty()) p->note = how + (p->note.empty() ? "" : " " + p->note);
        p->finish();
        {
            std::lock_guard lock(mu);
            result = std::move(p);
        }
        set(kDone, "Done");
    }
};

ProfileJob::ProfileJob(ProfileRequest r, std::function<void()> notify) : req_(std::move(r)), impl_(std::make_unique<Impl>()) {
    impl_->notify = std::move(notify);
    impl_->check = req_.check;
    Impl* m = impl_.get();
    const ProfileRequest* req = &req_;
    impl_->thread = jthread_start([m, req] {
        m->work(*req);
        m->ended = true;
    });
}

ProfileJob::~ProfileJob() {
    // (Reading what was recorded can take long: that ends at once, with
    // the programs it runs. The recording is asked to end.)
    impl_->quit.source.request_stop();
    stop();
    // A profiler that does not end when asked (xctrace stuck on a machine
    // that will not let it trace) is killed, it and what it runs, after a
    // few seconds: blit does not wait on it for ever as it quits.
    for (int i = 0; i < 500 && !impl_->ended; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!impl_->ended) {
        std::lock_guard lock(impl_->mu);
        if (impl_->recording) impl_->run.signal(SIGKILL);
    }
    if (impl_->thread.joinable()) impl_->thread.join();
}

void ProfileJob::stop() {
    impl_->stop = true;
    std::lock_guard lock(impl_->mu);
    if (impl_->recording) impl_->run.signal(SIGINT);
}

ProfileJob::State ProfileJob::state() const {
    std::lock_guard lock(impl_->mu);
    return impl_->state;
}

std::string ProfileJob::status() const {
    std::lock_guard lock(impl_->mu);
    return impl_->status;
}

double ProfileJob::elapsed() const {
    std::lock_guard lock(impl_->mu);
    if (impl_->state != kRecording) return 0;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - impl_->started).count();
}

std::shared_ptr<Profile> ProfileJob::result() const {
    std::lock_guard lock(impl_->mu);
    return impl_->result;
}

std::shared_ptr<Profile> ProfileJob::held() const {
    std::lock_guard lock(impl_->mu);
    return impl_->held;
}

std::string ProfileJob::database() const {
    std::lock_guard lock(impl_->mu);
    return impl_->database;
}

std::string ProfileJob::trace() const {
    std::lock_guard lock(impl_->mu);
    return impl_->trace;
}

std::string ProfileJob::report() const {
    std::lock_guard lock(impl_->mu);
    return impl_->report;
}

std::string ProfileJob::error() const {
    std::lock_guard lock(impl_->mu);
    return impl_->error;
}

bool program_has_gpu_code(const std::string& program) {
    std::string host, there = program;
    std::shared_ptr<Remote> remote;
    if (split_remote(program, &host, &there)) {
        remote = remote_for(program, &there, kRemoteWaitMs);
        if (!remote) return false;
    }
    Run r;
    std::string ignore;
    if (!start(remote, {"grep", "-q", "-a", "-m1", kHipProgramMark, "--", there}, "", &r, &ignore)) return false;
    return finish(r, nullptr, nullptr) == 0;
}

std::string perf_stat_tsv(std::string_view text) {
    // (The count, then what it comes to (insn per cycle, % of branches
    // missed): the figures first, the event's names after them to be cut
    // where there is no room; an uncounted event's count left empty, and
    // why in its metric's place, so the column is numbers alone.)
    std::string out = "Count\tMetric\tEvent\tUnit\tRunning %\n";
    bool any = false;
    auto cell = [](std::string_view v) {
        std::string c(v);
        for (char& ch : c)
            if (ch == '\t' || ch == '\n') ch = ' ';
        return c;
    };
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (!l.starts_with('{')) continue;
        json::Doc doc;
        if (!doc.parse(std::string(l))) continue;
        const json::Value r = doc.root();
        const std::string_view event = r["event"].str();
        if (event.empty()) continue;
        // (Counts are strings, "<not counted>" or "<not supported>" where none came.)
        std::string count = r["counter-value"].is_number() ? std::format("{}", r["counter-value"].number()) : std::string(r["counter-value"].str());
        if (!count.empty() && count.front() != '<') {
            const double v = std::strtod(count.c_str(), nullptr);
            count = v == std::floor(v) && v < 1e15 ? std::format("{}", static_cast<u64>(v)) : std::format("{:.3f}", v);
        }
        std::string running;
        if (r["pcnt-running"].is_number()) running = std::format("{:.0f}", r["pcnt-running"].number());
        std::string metric = r["metric-value"].is_number() ? std::format("{:.3f}", r["metric-value"].number()) : std::string(r["metric-value"].str());
        if (!metric.empty() && !r["metric-unit"].str().empty()) metric += " " + std::string(r["metric-unit"].str());
        else if (r["metric-unit"].str().empty()) metric.clear();  // (a value of nothing)
        if (count.starts_with('<')) {
            metric = count.substr(1, count.size() - (count.ends_with('>') ? 2 : 1));
            count.clear();
        }
        out += cell(count) + "\t" + cell(metric) + "\t" + cell(event) + "\t" + cell(r["unit"].str()) + "\t" + running + "\n";
        any = true;
    }
    return any ? out : std::string();
}

bool is_recording(std::string_view path, std::string_view head) {
    std::string_view p = path;
    while (p.size() > 1 && p.back() == '/') p.remove_suffix(1);
    return p.ends_with(".trace") || head.starts_with("PERFILE2");
}

bool read_recording(const std::string& path, std::stop_token stop, Profile* out, std::string* why) {
    std::string host, there = path;
    std::shared_ptr<Remote> remote;
    if (split_remote(path, &host, &there)) {
        remote = remote_for(path, &there, kRemoteWaitMs, stop);
        if (!remote) return *why = remote_error(path), false;
    }
    while (there.size() > 1 && there.back() == '/') there.pop_back();
    const std::string prefix = host.empty() ? std::string() : remote_prefix(host);
    const bool trace = there.ends_with(".trace");
    const std::string tool = trace ? "xctrace" : "perf";
    // Its tables, each tried (a Time Profiler's, else a Virtual Memory
    // Trace's, else a System Call Trace's); perf's samples, as recorded.
    std::vector<std::vector<std::string>> reads;
    ProfileRequest::Kind kind = ProfileRequest::kTime;
    if (!trace) {
        Run events;
        std::string names, ignore;
        if (start(remote, {"perf", "evlist", "-i", there}, parent_of(there), &events, &ignore)) {
            std::stop_callback ends(stop, [&events] { events.signal(SIGTERM); });
            if (finish(events, &names, &ignore, std::string::npos, stop) == 0) kind = perf_kind(names);
        }
    }
    if (trace) {
        for (const char* table : {"time-profile", "virtual-memory", "syscall"}) {
            std::vector<std::string> read = kXctrace;
            read.insert(read.end(), {"export", "--input", there, "--xpath", "/trace-toc/run[@number=\"1\"]/data/table[@schema=\"" + std::string(table) + "\"]"});
            reads.push_back(std::move(read));
        }
    } else if (kind == ProfileRequest::kWaiting) {
        // (With when each thread ran again; where that was not recorded, perf script takes the option all the same.)
        reads.push_back({"perf", "script", "-i", there, "-F", "comm,tid,time,period,ip,sym,symoff,dso,srcline", "--full-source-path", "--show-switch-events"});
    } else {
        // (With the CPU each sample was on, where it was recorded
        // (--sample-cpu, or -a); else, as perf refuses that field, without.)
        reads.push_back({"perf", "script", "-i", there, "-F", "comm,tid,cpu,time,period,ip,sym,symoff,dso,srcline", "--full-source-path"});
        reads.push_back({"perf", "script", "-i", there, "-F", "comm,tid,time,period,ip,sym,symoff,dso,srcline", "--full-source-path"});
    }
    std::string last_why;
    for (const std::vector<std::string>& read : reads) {
        if (stop.stop_requested()) return *why = "Stopped", false;
        std::string text, err;
        int code = 0;
        std::optional<Mapped> mapped;  // (perf's text: written to a file as it comes, and read from there)
        if (trace) {
            Run r;
            if (!start(remote, read, parent_of(there), &r, &err)) return *why = err, false;
            code = finish(r, &text, &err, std::string::npos, stop);
        } else {
            int fd = -1;
            if (!perf_script_to_file(remote, read, parent_of(there), &err, &fd, &code, stop)) return *why = err, false;
            mapped.emplace(fd);
            ::close(fd);
        }
        if (stop.stop_requested()) return *why = "Stopped", false;
        const std::string_view said = mapped ? mapped->text() : std::string_view(text);
        if (code == 127) return *why = not_installed(tool, host), false;
        if (code != 0 && said.empty()) {
            last_why = tool + " could not read it: " + last_line(err);
            continue;
        }
        Profile p;
        std::string perr;
        bool ok;
        if (trace) {
            ok = parse_xctrace_named(remote, text, prefix, &p, &perr, stop);
            p.kind = text.find("schema name=\"virtual-memory\"") != std::string::npos ? "memory" : text.find("schema name=\"syscall\"") != std::string::npos ? "waiting" : "time";
        } else {
            const std::unordered_map<std::string, std::string> lines = perf_lines_found(said, remote, stop);
            if (kind == ProfileRequest::kWaiting) {
                ok = parse_perf_script(perf_waits_as_samples(said), prefix, &p, &perr, 1, &lines, stop);
                if (!ok) perr = "its context switches do not say when each thread ran again, so not how long it waited: record with perf record -e context-switches -c 1 --switch-events -g";
            } else {
                bool huge = false;
                ok = parse_perf_script(said, prefix, &p, &perr, kind == ProfileRequest::kMemory ? page_bytes(remote, &huge, stop) : 1, &lines, stop);
                if (kind == ProfileRequest::kMemory) p.unit = "bytes";
            }
            p.kind = kind == ProfileRequest::kMemory ? "memory" : kind == ProfileRequest::kWaiting ? "waiting" : "time";
        }
        if (stop.stop_requested()) return *why = "Stopped", false;
        if (!ok) {
            last_why = perr;
            continue;
        }
        p.backend = tool;
        p.host = host;
        p.program = std::string(there.substr(there.find_last_of('/') + 1));
        p.finish();
        *out = std::move(p);
        return true;
    }
    *why = last_why.empty() ? "nothing in it to read" : last_why;
    return false;
}

// ---------------------------------------------------------------- instructions' costs

namespace {
// An instruction's line of objdump's: "  1139:\tpush %rbp" (GNU), "100003f40:  \tsub sp..." (LLVM's).
bool insn_line(std::string_view l, u64* addr) {
    size_t i = 0;
    while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
    const size_t colon = l.find(':', i);
    if (colon == std::string_view::npos || colon == i || colon + 1 >= l.size()) return false;
    const auto [end, ec] = std::from_chars(l.data() + i, l.data() + colon, *addr, 16);
    return ec == std::errc() && end == l.data() + colon && (l[colon + 1] == ' ' || l[colon + 1] == '\t');
}
}  // namespace

std::string annotate_insns(std::string_view disasm, const std::map<u64, u64>& costs, bool image_base, u64 image_start, std::string_view unit, u64* matched) {
    // The function's first instruction (where "symbol" offsets count from).
    u64 first = ~0ull;
    for (size_t at = 0; at < disasm.size();) {
        size_t nl = disasm.find('\n', at);
        if (nl == std::string_view::npos) nl = disasm.size();
        u64 a = 0;
        if (insn_line(disasm.substr(at, nl - at), &a)) {
            first = a;
            break;
        }
        at = nl + 1;
    }
    u64 own = 0;
    for (const auto& [a, w] : costs) own += w;
    *matched = 0;
    auto cost_of = [&](u64 a) -> u64 {
        const u64 key = image_base ? a - image_start : a - first;
        const auto it = costs.find(key);
        return it == costs.end() ? 0 : it->second;
    };
    auto amount = [&](u64 w) {
        if (unit == "ns") return time_text(static_cast<double>(w));
        return std::to_string(w) + (unit.empty() ? std::string() : " " + std::string(unit));
    };
    std::string out;
    for (size_t at = 0; at < disasm.size();) {
        size_t nl = disasm.find('\n', at);
        if (nl == std::string_view::npos) nl = disasm.size();
        std::string_view l = disasm.substr(at, nl - at);
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        u64 a = 0;
        std::string head(21, ' ');
        if (insn_line(l, &a) && first != ~0ull) {
            if (const u64 w = cost_of(a)) {
                *matched += w;
                head = std::format("{:>6.1f}% {:>11}  ", own ? 100.0 * static_cast<double>(w) / static_cast<double>(own) : 0.0, amount(w));
            }
        } else if (l.empty() || l.starts_with("Disassembly of") || l.find("file format") != std::string_view::npos) {
            if (!out.empty() && l.empty() && !out.ends_with("\n\n")) out += '\n';
            continue;
        }
        out += head;
        out.append(l);
        out += '\n';
    }
    return out;
}

bool nm_symbol(std::string_view nm, std::string_view name, u64* start, u64* end) {
    // "0000000000001139 T square" (and Mach-O's "_square"), sorted by address.
    struct Sym {
        u64 at;
        std::string_view name;
    };
    std::vector<Sym> syms;
    for (size_t at = 0; at < nm.size();) {
        size_t nl = nm.find('\n', at);
        if (nl == std::string_view::npos) nl = nm.size();
        const std::string_view l = nm.substr(at, nl - at);
        at = nl + 1;
        const size_t sp = l.find(' ');
        if (sp == std::string_view::npos || sp + 3 > l.size() || l[sp + 2] != ' ') continue;
        u64 a = 0;
        if (std::from_chars(l.data(), l.data() + sp, a, 16).ec != std::errc()) continue;
        std::string_view n = l.substr(sp + 3);
        while (!n.empty() && (n.back() == '\r' || n.back() == ' ')) n.remove_suffix(1);
        syms.push_back({a, n});
    }
    auto bare = [](std::string_view n) { return n.substr(0, n.find('(')); };
    for (int pass = 0; pass < 3; ++pass)
        for (size_t i = 0; i < syms.size(); ++i) {
            const std::string_view n = syms[i].name;
            const bool hit = pass == 0 ? n == name : pass == 1 ? (n.starts_with('_') && n.substr(1) == name) : (!bare(name).empty() && bare(n) == bare(name));
            if (!hit) continue;
            *start = syms[i].at;
            *end = 0;
            for (size_t j = i + 1; j < syms.size(); ++j)
                if (syms[j].at > syms[i].at) {
                    *end = syms[j].at;
                    break;
                }
            if (!*end) *end = *start + 4096;  // (the last: as far as it may go)
            return true;
        }
    return false;
}

u64 otool_text_vmaddr(std::string_view otool) {
    const size_t seg = otool.find("segname __TEXT\n");
    if (seg == std::string_view::npos) return 0;
    const size_t at = otool.find("vmaddr", seg);
    if (at == std::string_view::npos) return 0;
    std::string_view v = otool.substr(at + 6);
    while (!v.empty() && v.front() == ' ') v.remove_prefix(1);
    if (v.starts_with("0x")) v.remove_prefix(2);
    u64 a = 0;
    std::from_chars(v.data(), v.data() + v.size(), a, 16);
    return a;
}

}  // namespace blit

#include "profwrite.hpp"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "json.hpp"
#include "profile.hpp"

namespace blit {

namespace {

constexpr u32 kNoFrame = ~0u;

// The functions from a tree's root to one of its nodes, the outermost first (the root itself is none).
std::vector<u32> path_to(const Profile& p, u32 root, u32 node) {
    std::vector<u32> out;
    for (; node != root && node < p.nodes.size() && !p.thread_root(node) && node != 0; node = p.nodes[node].parent) out.push_back(p.nodes[node].func);
    std::ranges::reverse(out);
    return out;
}

// Each place of a tree with weight of its own, in the tree's order.
template <typename Fn>
void each_leaf(const Profile& p, u32 root, Fn&& fn) {
    std::vector<u32> open = {root};
    while (!open.empty()) {
        const u32 n = open.back();
        open.pop_back();
        if (n >= p.nodes.size()) continue;
        if (n != root && p.nodes[n].self) fn(n, p.nodes[n].self);
        for (size_t k = p.nodes[n].kids.size(); k-- > 0;) open.push_back(p.nodes[n].kids[k]);
    }
}

// A thread's samples: (node, weight), those one after another at the same place made one.
std::vector<std::pair<u32, u64>> samples_of(const Profile& p, const ProfileThread& t) {
    std::vector<std::pair<u32, u64>> out;
    u64 all = 0;
    for (const Profile::Sample& s : p.timeline) {
        if (s.thread != t.id) continue;
        all += s.w;
        if (!out.empty() && out.back().first == s.thread_leaf) out.back().second += s.w;
        else out.emplace_back(s.thread_leaf, s.w);
    }
    if (all == t.weight && all) return out;
    out.clear();  // (not every sample's time is known: the tree has them all)
    each_leaf(p, t.root, [&](u32 n, u64 w) { out.emplace_back(n, w); });
    return out;
}

}  // namespace

std::string profile_speedscope(const Profile& p) {
    struct Lane {
        std::string name;
        std::vector<std::pair<std::vector<u32>, u64>> samples;  // (their frames, by their place in `frames`)
        u64 all = 0;
    };
    std::vector<Lane> lanes;
    std::vector<u32> frames;  // the functions seen (not the roots', which have no name), by their place in p.funcs
    std::vector<u32> place(p.funcs.size(), kNoFrame);
    auto lane = [&](std::string name, u32 root, const std::vector<std::pair<u32, u64>>& samples) {
        Lane& l = lanes.emplace_back();
        l.name = std::move(name);
        for (const auto& [node, weight] : samples) {
            std::vector<u32> path = path_to(p, root, node);
            for (u32& f : path) {
                if (place[f] == kNoFrame) place[f] = static_cast<u32>(frames.size()), frames.push_back(f);
                f = place[f];
            }
            l.samples.emplace_back(std::move(path), weight);
            l.all += weight;
        }
    };
    for (const ProfileThread& t : p.by_thread) lane(t.name.empty() ? "thread " + std::to_string(t.id) : t.name, t.root, samples_of(p, t));
    if (p.by_thread.empty()) {
        std::vector<std::pair<u32, u64>> samples;
        each_leaf(p, 0, [&](u32 n, u64 weight) { samples.emplace_back(n, weight); });
        lane("all", 0, samples);
    }

    json::Writer w;
    w.begin_object();
    w.member("$schema", "https://www.speedscope.app/file-format-schema.json");
    w.member("exporter", "blit");
    w.member("name", p.program.substr(p.program.find_last_of('/') + 1) + (p.args.empty() ? "" : " " + p.args));
    w.key("shared").begin_object().key("frames").begin_array();
    for (const u32 i : frames) {
        const ProfileFunc& f = p.funcs[i];
        w.begin_object().member("name", f.name);
        if (!f.file.empty()) w.member("file", f.file);
        if (!f.file.empty() && f.line) w.member("line", f.line);
        w.end_object();
    }
    w.end_array().end_object();
    const char* const unit = p.unit == "ns" ? "nanoseconds" : p.unit == "bytes" ? "bytes" : "none";
    w.key("profiles").begin_array();
    for (const Lane& l : lanes) {
        w.begin_object().member("type", "sampled").member("name", l.name).member("unit", unit).member("startValue", 0).member("endValue", l.all);
        w.key("samples").begin_array();
        for (const auto& [path, weight] : l.samples) {
            w.begin_array();
            for (const u32 f : path) w.value(f);
            w.end_array();
        }
        w.end_array().key("weights").begin_array();
        for (const auto& [path, weight] : l.samples) w.value(weight);
        w.end_array().end_object();
    }
    w.end_array().end_object();
    return std::move(w.out) + "\n";
}

std::string profile_collapsed(const Profile& p) {
    // (Two functions of one name, in two libraries, are one here: their stacks are added up.)
    std::map<std::string, u64> stacks;
    each_leaf(p, 0, [&](u32 n, u64 weight) {
        std::string s;
        for (const u32 f : path_to(p, 0, n)) {
            if (!s.empty()) s += ';';
            // (What would end a frame or a line: as perf's stackcollapse writes them.)
            for (const char c : p.funcs[f].name) s += c == ';' ? ':' : c == '\n' || c == '\r' ? ' ' : c;
        }
        stacks[s] += weight;
    });
    std::string out;
    for (const auto& [s, weight] : stacks) out += s + " " + std::to_string(weight) + "\n";
    return out;
}

std::string profile_exported(const Profile& p, const std::string& name) { return name.ends_with(".json") ? profile_speedscope(p) : profile_collapsed(p); }

}  // namespace blit

#include "graphfold.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace blit {

std::string fold_counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string fold_cut(std::string_view s, size_t most) {
    size_t chars = 0;
    for (size_t i = 0; i < s.size(); ++i)
        if ((s[i] & 0xC0) != 0x80 && ++chars > most) return std::string(s.substr(0, i)) + "\xE2\x80\xA6";
    return std::string(s);
}

std::string fold_label(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '#' || c == '"' || c == '<' || c == '>' || c == '&' || c == '`' || c == ';' || c == '\\' || c == '|') out += "#" + std::to_string(static_cast<int>(c)) + ";";
        else out += static_cast<u8>(c) < ' ' ? ' ' : c;
    }
    return out;
}

std::vector<std::vector<u32>> fold_edges(const std::vector<std::vector<FoldWay>>& ways) {
    std::vector<std::vector<u32>> to(ways.size());
    for (size_t v = 0; v < ways.size(); ++v)
        for (const FoldWay& w : ways[v]) to[v].push_back(w.to);
    return to;
}

namespace {

// A level of the graph's boxes, and the groups they are put in on the next.
struct Level : FoldLevel {
    std::vector<u32> group;   // each box's, on the level after (none: all in one)
    size_t groups = 1;
    std::vector<size_t> diagram;  // each group's
};

}  // namespace

void fold_draw(const FoldGraph& g, u32 chosen, DiagramPage* page, size_t top) {
    const u32 n = static_cast<u32>(g.items.size());
    std::vector<Level> levels(1);
    levels[0].ways = g.ways;
    levels[0].up = g.up;
    for (u32 v = 0; v < n; ++v) levels[0].holds.push_back({v});
    while (levels.back().ways.size() > kFoldMost) {
        Level& l = levels.back();
        l.group = g.groups(l);
        l.groups = 1 + *std::ranges::max_element(l.group);
        if (l.groups >= l.ways.size()) break;
        Level next;
        next.ways.resize(l.groups), next.up.resize(l.up.empty() ? 0 : l.groups), next.holds.resize(l.groups);
        std::vector<bool> known(l.groups);
        std::vector<std::set<u32>> led(l.groups);
        for (u32 v = 0; v < l.ways.size(); ++v) {
            const u32 in = l.group[v];
            if (!l.up.empty()) {
                const u32 over = l.group[l.up[v]];
                if (over != in) next.up[in] = over, known[in] = true;
                else if (!known[in]) next.up[in] = in;
            }
            next.holds[in].insert(next.holds[in].end(), l.holds[v].begin(), l.holds[v].end());
            for (const FoldWay& w : l.ways[v])
                if (const u32 to = l.group[w.to]; to != in && led[in].insert(to).second) next.ways[in].push_back({to, {}});
        }
        levels.push_back(std::move(next));
    }
    if (!levels.back().group.empty()) levels.back().group.clear(), levels.back().groups = 1;
    // Each level's groups' diagrams, the last level's one at `top`.
    size_t diagrams = page->diagrams.size();
    for (size_t l = levels.size(); l-- > 0;)
        for (size_t k = 0; k < levels[l].groups; ++k) levels[l].diagram.push_back(l + 1 == levels.size() ? top : diagrams++);
    page->diagrams.resize(diagrams);
    auto group_of = [&](size_t l, u32 v) { return levels[l].group.empty() ? 0 : levels[l].group[v]; };
    // A group's box: the first of what it holds, and how many more.
    auto lead = [&](size_t l, u32 v) { return *std::ranges::min_element(levels[l].holds[v], {}, [&](u32 k) { return g.rank[k]; }); };
    auto group_name = [&](size_t l, u32 v) {
        const size_t more = levels[l].holds[v].size() - 1;
        return fold_cut(g.items[lead(l, v)].name, 40) + (more ? " and " + std::to_string(more) + " more" : "");
    };
    for (size_t l = levels.size(); l-- > 0;) {
        const Level& level = levels[l];
        std::vector<std::string> source(level.groups, std::string("flowchart ") + g.direction + "\n" + g.classes + "    classDef away stroke-dasharray:4 3\n");
        std::vector<std::vector<u32>> beside(level.groups);  // (the groups that stand on each one's diagram)
        std::vector<size_t> left_out(level.groups);
        std::vector<std::map<int, std::vector<u32>>> framed(level.groups);  // (each frame's boxes, by diagram)
        for (u32 v = 0; v < level.ways.size(); ++v) {
            const u32 in = group_of(l, v);
            const size_t on = level.diagram[in];
            if (l == 0) {
                const FoldItem& it = g.items[v];
                source[in] += "    n" + std::to_string(v) + it.open + fold_label(fold_cut(it.name, 60)) + (it.what.empty() ? "" : "<br>" + fold_label(it.what)) + it.close + (it.css.empty() ? "" : ":::" + it.css) + "\n";
                if (it.frame >= 0) framed[in][it.frame].push_back(v);
                DiagramNode d = it.node;
                d.diagram = on, d.id = "n" + std::to_string(v);
                if (v == chosen) page->chosen = static_cast<int>(page->nodes.size());
                page->nodes.push_back(std::move(d));
            } else {
                const std::string name = group_name(l, v);
                source[in] += "    n" + std::to_string(v) + "[[\"" + fold_label(name) + "\"]]\n";
                DiagramNode d;
                d.diagram = on, d.id = "n" + std::to_string(v);
                d.about = fold_counted(level.holds[v].size(), g.one, g.many) + ": " + name;
                d.into = static_cast<int>(levels[l - 1].diagram[v]);
                page->nodes.push_back(std::move(d));
            }
        }
        // The frames, those in others inside them (one with nothing of its own on a diagram too, where one in it has).
        for (u32 k = 0; k < level.groups; ++k) {
            std::map<int, std::set<int>> inside;
            for (const auto& [f, boxes] : framed[k])
                for (int at = f; at >= 0; at = g.frames[static_cast<size_t>(at)].parent) inside[g.frames[static_cast<size_t>(at)].parent].insert(at);
            const std::function<void(int)> say = [&](int f) {
                source[k] += "    subgraph f" + std::to_string(f) + "[\"" + fold_label(fold_cut(g.frames[static_cast<size_t>(f)].name, 60)) + "\"]\n";
                if (const auto own = framed[k].find(f); own != framed[k].end())
                    for (const u32 v : own->second) source[k] += "    n" + std::to_string(v) + "\n";
                for (const int in : inside[f]) say(in);
                source[k] += "    end\n";
            };
            for (const int f : std::set<int>(inside[-1])) say(f);
        }
        // The ways: those to and from another group go to a box that stands for it.
        std::set<std::pair<std::string, std::string>> drawn;
        auto stands = [&](u32 on, u32 other) -> std::string {
            std::vector<u32>& there = beside[on];
            const std::string id = "s" + std::to_string(other);
            if (std::ranges::contains(there, other)) return id;
            if (there.size() >= kFoldMost) return ++left_out[on], std::string();
            there.push_back(other);
            const std::string name = group_name(l + 1, other);
            source[on] += "    " + id + "([\"" + fold_label(name) + "\"]):::away\n";
            DiagramNode d;
            d.diagram = level.diagram[on], d.id = id;
            d.about = "On another diagram: " + name;
            d.into = static_cast<int>(level.diagram[other]);
            page->nodes.push_back(std::move(d));
            return id;
        };
        auto line = [&](u32 on, const std::string& from, const std::string& to, const FoldWay& w) {
            if (from.empty() || to.empty() || ((from[0] == 's' || to[0] == 's') && !drawn.emplace(std::to_string(on) + from, to).second)) return;
            const std::string arrow = w.line == '=' ? "==>" : w.line == '.' ? "-.->" : "-->";
            source[on] += "    " + from + " " + arrow + (w.when.empty() ? " " : "|\"" + fold_label(fold_cut(w.when, 24)) + "\"| ") + to + "\n";
        };
        for (u32 v = 0; v < level.ways.size(); ++v)
            for (const FoldWay& w : level.ways[v]) {
                const u32 in = group_of(l, v), there = group_of(l, w.to);
                const std::string from = "n" + std::to_string(v), to = "n" + std::to_string(w.to);
                if (in == there) {
                    line(in, from, to, w);
                } else {
                    line(in, from, stands(in, there), w);
                    line(there, stands(there, in), to, {w.to, {}, w.line});
                }
            }
        for (u32 k = 0; k < level.groups; ++k) {
            DiagramPart& p = page->diagrams[level.diagram[k]];
            p.source = std::move(source[k]);
            if (l + 1 == levels.size()) {
                if (p.name.empty()) p.name = "All " + fold_counted(n, g.one, g.many);
            } else {
                p.name = group_name(l + 1, k);
                p.up = static_cast<int>(levels[l + 1].diagram[group_of(l + 1, k)]);
                if (left_out[k]) p.about = "More of its neighbours than are drawn.";
            }
        }
    }
}

}  // namespace blit

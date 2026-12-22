#include "irgraph.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

#include "addrsrc.hpp"

namespace blit {

namespace {

constexpr u32 kNo = ~u32{0};

using Edges = std::vector<std::vector<u32>>;

// A graph's nodes from a root on, each before those first come to by it.
void preorder(const Edges& to, u32 root, std::vector<bool>& seen, std::vector<u32>& out) {
    std::vector<u32> next{root};
    while (!next.empty()) {
        const u32 v = next.back();
        next.pop_back();
        if (seen[v]) continue;
        seen[v] = true;
        out.push_back(v);
        for (auto w = to[v].rbegin(); w != to[v].rend(); ++w)
            if (!seen[*w]) next.push_back(*w);
    }
}

// Each node's parent in the dominator tree, its own number where none but
// the graph's start is: `first`, then the nodes nothing leads to, then any
// left (a cycle nothing leads into).
std::vector<u32> dominator_forest(Edges to, u32 first) {
    const u32 n = static_cast<u32>(to.size());
    std::vector<bool> led(n), seen(n);
    for (u32 v = 0; v < n; ++v)
        for (const u32 w : to[v]) led[w] = led[w] || w != v;
    std::vector<u32> starts, order;
    auto start = [&](u32 v) {
        if (v < n && !seen[v]) starts.push_back(v), preorder(to, v, seen, order);
    };
    start(first);
    for (u32 v = 0; v < n; ++v)
        if (!led[v]) start(v);
    for (u32 v = 0; v < n; ++v) start(v);
    to.push_back(std::move(starts));
    std::vector<u32> up = ir_dominators(to, n);
    up.pop_back();
    for (u32 v = 0; v < n; ++v)
        if (up[v] == n) up[v] = v;
    return up;
}

Edges children(const std::vector<u32>& up) {
    Edges down(up.size());
    for (u32 v = 0; v < up.size(); ++v)
        if (up[v] != v) down[up[v]].push_back(v);
    return down;
}

// A forest's nodes, each before those under it.
std::vector<u32> tree_order(const std::vector<u32>& up, const Edges& down) {
    std::vector<bool> seen(up.size());
    std::vector<u32> order;
    for (u32 v = 0; v < up.size(); ++v)
        if (up[v] == v) preorder(down, v, seen, order);
    return order;
}

std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// UTF-8 text no longer than `most` characters.
std::string cut(std::string_view s, size_t most) {
    size_t chars = 0;
    for (size_t i = 0; i < s.size(); ++i)
        if ((s[i] & 0xC0) != 0x80 && ++chars > most) return std::string(s.substr(0, i)) + "\xE2\x80\xA6";
    return std::string(s);
}

// In a Mermaid label: what it would read as its own, by its number.
std::string label_text(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '#' || c == '"' || c == '<' || c == '>' || c == '&' || c == '`' || c == ';' || c == '\\' || c == '|') out += "#" + std::to_string(static_cast<int>(c)) + ";";
        else out += static_cast<u8>(c) < ' ' ? ' ' : c;
    }
    return out;
}

// "14-15, 18": lines in order, the first few of their runs.
std::string runs(const std::set<u32>& lines) {
    std::string out;
    size_t some = 0;
    for (auto l = lines.begin(); l != lines.end();) {
        if (++some > 4) return out + ", \xE2\x80\xA6";
        const u32 from = *l;
        u32 to = from;
        while (++l != lines.end() && *l == to + 1) ++to;
        out += (out.empty() ? "" : ", ") + std::to_string(from) + (to > from ? "-" + std::to_string(to) : "");
    }
    return out;
}

// Where each line of a text starts.
std::vector<u32> line_starts(std::string_view text) {
    std::vector<u32> at{0};
    for (size_t nl = text.find('\n'); nl != std::string_view::npos; nl = text.find('\n', nl + 1)) at.push_back(static_cast<u32>(nl + 1));
    return at;
}
u32 row_of(const std::vector<u32>& starts, u32 at) { return static_cast<u32>(std::ranges::upper_bound(starts, at) - starts.begin() - 1); }

// What is drawn: its boxes, the ways between them, and the tree they are grouped by.
struct Item {
    std::string name, what;  // the two lines of its box
    DiagramNode node;        // (what is said of it, and its lines)
    enum : u8 { kPlain, kStart, kElsewhere } kind = kPlain;
};
struct Way {
    u32 to = 0;
    std::string when;
    bool back = false;
};
struct Graph {
    std::vector<Item> items;
    std::vector<std::vector<Way>> ways;
    std::vector<u32> up;
    const char* direction = "TD";
    const char* one = "block";
    const char* many = "blocks";
};

Edges plain(const std::vector<std::vector<Way>>& ways) {
    Edges to(ways.size());
    for (size_t v = 0; v < ways.size(); ++v)
        for (const Way& w : ways[v]) to[v].push_back(w.to);
    return to;
}

// The graph on the page: one diagram, or its groups' and one of those.
void draw(const Graph& g, u32 chosen, DiagramPage* page) {
    const u32 n = static_cast<u32>(g.items.size());
    std::vector<u32> rank(n);  // (each box's place in the tree)
    {
        const std::vector<u32> order = tree_order(g.up, children(g.up));
        for (u32 k = 0; k < order.size(); ++k) rank[order[k]] = k;
    }
    // The boxes of each level: the first the graph's own, each after it the
    // groups of the one before.
    struct Level {
        std::vector<std::vector<Way>> ways;
        std::vector<u32> up, group;           // (group: each box's, on the level after)
        std::vector<std::vector<u32>> holds;  // the graph's own in each
        size_t groups = 1;
    };
    std::vector<Level> levels(1);
    levels[0].ways = g.ways;
    levels[0].up = g.up;
    for (u32 v = 0; v < n; ++v) levels[0].holds.push_back({v});
    while (levels.back().up.size() > kIrGraphMost) {
        Level& l = levels.back();
        l.group = ir_groups(l.up, kIrGraphMost);
        l.groups = 1 + *std::ranges::max_element(l.group);
        if (l.groups >= l.up.size()) break;
        Level next;
        next.ways.resize(l.groups), next.up.resize(l.groups), next.holds.resize(l.groups);
        std::vector<bool> known(l.groups);
        for (u32 v = 0; v < l.up.size(); ++v) {
            const u32 in = l.group[v], over = l.group[l.up[v]];
            if (over != in) next.up[in] = over, known[in] = true;
            else if (!known[in]) next.up[in] = in;
            next.holds[in].insert(next.holds[in].end(), l.holds[v].begin(), l.holds[v].end());
            for (const Way& w : l.ways[v])
                if (const u32 to = l.group[w.to]; to != in && !std::ranges::contains(next.ways[in], to, &Way::to)) next.ways[in].push_back({to, {}, false});
        }
        levels.push_back(std::move(next));
    }
    if (!levels.back().group.empty()) levels.back().group.clear(), levels.back().groups = 1;
    // Each level's groups' diagrams, the last level's one first.
    std::vector<size_t> first(levels.size());
    size_t diagrams = 0;
    for (size_t l = levels.size(); l-- > 0;) first[l] = std::exchange(diagrams, diagrams + levels[l].groups);
    page->diagrams.resize(diagrams);
    auto group_of = [&](size_t l, u32 v) { return levels[l].group.empty() ? 0 : levels[l].group[v]; };
    // A group's box: the first in the tree of what it holds, and how many more.
    auto lead = [&](size_t l, u32 v) { return *std::ranges::min_element(levels[l].holds[v], {}, [&](u32 k) { return rank[k]; }); };
    auto group_name = [&](size_t l, u32 v) {
        const size_t more = levels[l].holds[v].size() - 1;
        return cut(g.items[lead(l, v)].name, 40) + (more ? " and " + std::to_string(more) + " more" : "");
    };
    for (size_t l = levels.size(); l-- > 0;) {
        const Level& level = levels[l];
        std::vector<std::string> source(level.groups, std::string("flowchart ") + g.direction + "\n    classDef away stroke-dasharray:4 3\n");
        std::vector<std::vector<u32>> beside(level.groups);  // (the groups that stand on each one's diagram)
        std::vector<size_t> left_out(level.groups);
        for (u32 v = 0; v < level.up.size(); ++v) {
            const u32 in = group_of(l, v);
            const size_t on = first[l] + in;
            if (l == 0) {
                const Item& it = g.items[v];
                const std::string words = label_text(cut(it.name, 60)) + (it.what.empty() ? "" : "<br>" + label_text(it.what));
                source[in] += "    n" + std::to_string(v) + (it.kind == Item::kStart ? "([\"" : it.kind == Item::kElsewhere ? "(\"" : "[\"") + words + (it.kind == Item::kStart ? "\"])" : it.kind == Item::kElsewhere ? "\"):::away" : "\"]") + "\n";
                DiagramNode d = it.node;
                d.diagram = on, d.id = "n" + std::to_string(v);
                if (v == chosen) page->chosen = static_cast<int>(page->nodes.size());
                page->nodes.push_back(std::move(d));
            } else {
                const std::string name = group_name(l, v);
                source[in] += "    n" + std::to_string(v) + "[[\"" + label_text(name) + "\"]]\n";
                DiagramNode d;
                d.diagram = on, d.id = "n" + std::to_string(v);
                d.about = counted(level.holds[v].size(), g.one, g.many) + ": " + name;
                d.into = static_cast<int>(first[l - 1] + v);
                page->nodes.push_back(std::move(d));
            }
        }
        // The ways: those to and from another group go to a box that stands for it.
        std::set<std::pair<std::string, std::string>> drawn;
        auto stands = [&](u32 on, u32 other) -> std::string {
            std::vector<u32>& there = beside[on];
            const std::string id = "s" + std::to_string(other);
            if (std::ranges::contains(there, other)) return id;
            if (there.size() >= kIrGraphMost) return ++left_out[on], std::string();
            there.push_back(other);
            const std::string name = group_name(l + 1, other);
            source[on] += "    " + id + "([\"" + label_text(name) + "\"]):::away\n";
            DiagramNode d;
            d.diagram = first[l] + on, d.id = id;
            d.about = "On another diagram: " + name;
            d.into = static_cast<int>(first[l] + other);
            page->nodes.push_back(std::move(d));
            return id;
        };
        auto line = [&](u32 on, const std::string& from, const std::string& to, const Way& w) {
            if (from.empty() || to.empty() || ((from[0] == 's' || to[0] == 's') && !drawn.emplace(std::to_string(on) + from, to).second)) return;
            const std::string arrow = w.back ? "==>" : "-->";
            source[on] += "    " + from + " " + arrow + (w.when.empty() ? " " : "|\"" + label_text(cut(w.when, 24)) + "\"| ") + to + "\n";
        };
        for (u32 v = 0; v < level.up.size(); ++v)
            for (const Way& w : level.ways[v]) {
                const u32 in = group_of(l, v), there = group_of(l, w.to);
                const std::string from = "n" + std::to_string(v), to = "n" + std::to_string(w.to);
                if (in == there) {
                    line(in, from, to, w);
                } else {
                    line(in, from, stands(in, there), w);
                    line(there, stands(there, in), to, {w.to, {}, w.back});
                }
            }
        for (u32 k = 0; k < level.groups; ++k) {
            DiagramPart& p = page->diagrams[first[l] + k];
            p.source = std::move(source[k]);
            if (l + 1 == levels.size()) {
                p.name = "All " + counted(n, g.one, g.many);
            } else {
                p.name = group_name(l + 1, k);
                p.up = static_cast<int>(first[l + 1] + group_of(l + 1, k));
                if (left_out[k]) p.about = "More of its neighbours than are drawn.";
            }
        }
    }
}

}  // namespace

std::vector<u32> ir_dominators(const Edges& to, u32 entry) {
    const u32 n = static_cast<u32>(to.size());
    std::vector<u32> up(n, kNo);
    if (entry >= n) return up;
    // The nodes by when all that is under each is done, last to first.
    std::vector<u32> order, number(n, kNo);
    {
        std::vector<std::pair<u32, size_t>> open{{entry, 0}};
        std::vector<bool> seen(n);
        seen[entry] = true;
        while (!open.empty()) {
            auto& [v, k] = open.back();
            if (k == to[v].size()) {
                number[v] = static_cast<u32>(order.size());
                order.push_back(v);
                open.pop_back();
            } else if (const u32 w = to[v][k++]; !seen[w]) {
                seen[w] = true;
                open.emplace_back(w, 0);
            }
        }
    }
    Edges from(n);
    for (const u32 v : order)
        for (const u32 w : to[v]) from[w].push_back(v);
    up[entry] = entry;
    for (bool changed = true; std::exchange(changed, false);)
        for (size_t k = order.size() - 1; k-- > 0;) {
            const u32 v = order[k];
            u32 best = kNo;
            for (u32 a : from[v]) {
                if (up[a] == kNo) continue;
                // (The first one over both.)
                while (best != kNo && a != best) {
                    if (number[a] < number[best]) a = up[a];
                    else best = up[best];
                }
                best = a;
            }
            if (up[v] != best) up[v] = best, changed = true;
        }
    return up;
}

std::vector<u32> ir_groups(const std::vector<u32>& up, size_t most) {
    const u32 n = static_cast<u32>(up.size());
    const Edges down = children(up);
    const std::vector<u32> order = tree_order(up, down);
    std::vector<u32> place(n), piece(n, kNo);
    for (u32 k = 0; k < order.size(); ++k) place[order[k]] = k;
    std::vector<size_t> size(n);
    u32 pieces = 0;
    // Trees beside each other, in as few groups as they fit in, in turn.
    auto pack = [&](std::vector<u32> trees) {
        std::ranges::sort(trees, {}, [&](u32 v) { return place[v]; });
        size_t held = most;
        for (const u32 v : trees) {
            if (held + size[v] > most) held = 0, ++pieces;
            held += size[v];
            piece[v] = pieces - 1;
        }
    };
    for (auto v = order.rbegin(); v != order.rend(); ++v) {
        std::vector<u32> under = down[*v];
        size_t all = 1;
        for (const u32 w : under) all += size[w];
        if (all > most) {
            std::ranges::stable_sort(under, std::greater{}, [&](u32 w) { return size[w]; });
            size_t k = 0;
            while (all > most) all -= size[under[k++]];
            under.resize(k);
            pack(std::move(under));
        }
        size[*v] = all;
    }
    std::vector<u32> roots;
    for (u32 v = 0; v < n; ++v)
        if (up[v] == v) roots.push_back(v);
    pack(std::move(roots));
    std::vector<u32> group(n), number(pieces, kNo);
    for (const u32 v : order) group[v] = piece[v] != kNo ? piece[v] : group[up[v]];
    u32 next = 0;
    for (u32& g : group) {
        if (number[g] == kNo) number[g] = next++;
        g = number[g];
    }
    return group;
}

std::string ir_function_full(const IrFunction& f) { return demangled(f.name); }

std::string ir_function_name(const IrFunction& f) {
    std::string s = demangled(f.name);
    if (s == f.name) return s;
    if (const size_t clone = s.find(" [clone"); clone != std::string::npos) s.resize(clone);
    for (const char* after : {" const", " volatile", " &", " &&"})
        if (s.ends_with(after)) s.resize(s.size() - std::string_view(after).size());
    if (!s.ends_with(')')) return s;
    int depth = 0;
    for (size_t i = s.size(); i-- > 0;) {
        depth += s[i] == ')' ? 1 : s[i] == '(' ? -1 : 0;
        if (depth == 0) return i ? s.substr(0, i) : s;
    }
    return s;
}

namespace {

// The last part of a function's name: "push_back" of "void std::vector<int>::push_back<int>".
std::string last_name(std::string_view s) {
    if (const size_t op = s.rfind("operator"); op != std::string_view::npos) return std::string(s.substr(op));
    std::string out;
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '<' || c == '(') ++depth;
        else if (c == '>' || c == ')') --depth;
        else if (depth > 0) continue;
        else if (c == ':' || c == ' ') out.clear();
        else if (c == '.') break;  // (.part.0: a piece of it)
        else out += c;
    }
    return out;
}

}  // namespace

std::vector<u32> ir_functions_of(const IrText& t, std::string_view text, const std::vector<u32>& line, u32 from, u32 to, std::string_view name) {
    const std::vector<u32> starts = line_starts(text);
    std::vector<u32> named, mostly;
    const std::string wanted = last_name(name);
    for (u32 f = 0; f < t.functions.size(); ++f) {
        size_t in = 0, all = 0;
        for (u32 row = row_of(starts, t.functions[f].at); row < std::min<size_t>(line.size(), row_of(starts, t.functions[f].end) + 1); ++row)
            if (line[row]) ++all, in += line[row] >= from && line[row] <= to;
        if (!in) continue;
        if (!wanted.empty() && last_name(ir_function_name(t.functions[f])) == wanted) named.push_back(f);
        if (in * 2 > all) mostly.push_back(f);
    }
    return named.empty() ? mostly : named;
}

DiagramPage ir_graph_page(IrGraphKind kind, const IrText& t, std::string_view text, u32 function, u64 at, const IrGraphPlace& place) {
    DiagramPage page;
    Graph g;
    const std::vector<u32> starts = line_starts(text);
    std::vector<u32> source_starts;
    if (!place.source_text.empty()) source_starts = line_starts(place.source_text);
    // A piece of the IR's lines, and the source's that it is of.
    auto lines_of = [&](u32 from, u32 to, DiagramNode* d) {
        const u32 a = row_of(starts, from), b = std::max(a, row_of(starts, to > from ? to - 1 : to));
        d->lines.push_back({place.tab, a + 1, b + 1});
        std::set<u32> of;
        for (u32 row = a; row <= b && row < place.line.size(); ++row)
            if (place.line[row]) of.insert(place.line[row]);
        u32 first = 0;
        for (u32 row = a; row <= b && row < place.line.size() && !first; ++row) first = place.line[row];
        for (auto l = of.begin(); place.source_tab && l != of.end();) {
            const u32 start = *l;
            u32 end = start;
            while (++l != of.end() && *l == end + 1) ++end;
            d->lines.push_back({place.source_tab, start, end});
        }
        d->file = first && !place.source.empty() ? place.source : place.file;
        d->line = first && !place.source.empty() ? first : a + 1;
        return std::pair{of, first};
    };
    // What a line of the source says, for a box.
    auto said = [&](u32 line) -> std::string {
        if (!line || line > source_starts.size()) return {};
        std::string_view l = std::string_view(place.source_text).substr(source_starts[line - 1]);
        l = l.substr(0, l.find_first_of("\r\n"));
        l.remove_prefix(std::min(l.find_first_not_of(" \t"), l.size()));
        return l.empty() ? std::string() : std::to_string(line) + ": " + cut(l, 40);
    };
    constexpr const char* kDot = " \xC2\xB7 ";
    u32 chosen = kNo;

    if (kind == IrGraphKind::kCalls) {
        g.direction = "LR", g.one = "function", g.many = "functions";
        page.title = "Calls: " + (place.source.empty() ? place.file : place.source).substr((place.source.empty() ? place.file : place.source).rfind('/') + 1);
        page.heading = page.title;
        const u32 own = static_cast<u32>(t.functions.size());
        std::map<std::string, size_t> names;
        for (const IrFunction& f : t.functions) ++names[ir_function_name(f)];
        std::unordered_map<std::string, u32> elsewhere;
        std::vector<std::vector<u32>> times(own);  // (how often each of its ways is called)
        g.ways.resize(own);
        for (u32 f = 0; f < own; ++f) {
            const IrFunction& fn = t.functions[f];
            Item it;
            const std::string full = demangled(fn.name);
            it.name = ir_function_name(fn);
            if (names[it.name] > 1) it.name = full;
            const auto [of, first] = lines_of(fn.at, fn.end, &it.node);
            it.what = fn.blocks.empty() ? std::string() : counted(fn.blocks.size(), "block", "blocks");
            if (fn.indirect) it.what += (it.what.empty() ? "" : kDot) + counted(fn.indirect, "call", "calls") + " by pointer";
            it.node.about = full + (it.what.empty() ? "" : kDot + it.what);
            g.items.push_back(std::move(it));
        }
        for (u32 f = 0; f < own; ++f)
            for (const IrCall& c : t.functions[f].calls) {
                u32 to = c.callee;
                if (to == kNo) {
                    const auto [e, fresh] = elsewhere.try_emplace(c.name, static_cast<u32>(g.items.size()));
                    to = e->second;
                    if (fresh) {
                        Item it;
                        it.kind = Item::kElsewhere;
                        it.name = ir_function_name({.name = c.name, .blocks = {}, .calls = {}});
                        it.node.about = demangled(c.name) + kDot + "its code is not in this file";
                        if (c.def != kNo) {
                            const u32 row = row_of(starts, c.def) + 1;
                            it.node.lines.push_back({place.tab, row, row});
                            it.node.file = place.file, it.node.line = row;
                        }
                        g.items.push_back(std::move(it));
                        g.ways.emplace_back();
                    }
                }
                const auto had = std::ranges::find(g.ways[f], to, &Way::to);
                if (had == g.ways[f].end()) g.ways[f].push_back({to, {}, false}), times[f].push_back(1);
                else ++times[f][static_cast<size_t>(had - g.ways[f].begin())];
            }
        for (u32 f = 0; f < own; ++f)
            for (size_t k = 0; k < g.ways[f].size(); ++k)
                if (times[f][k] > 1) g.ways[f][k].when = std::to_string(times[f][k]) + " calls";
        g.up = dominator_forest(plain(g.ways), kNo);
        if (function < own) chosen = function;
        if (g.items.empty()) {
            page.diagrams.push_back({"", "", "No function has its code in this " + place.ir + ".", {}});
            return page;
        }
        page.heading = page.title;
        draw(g, chosen, &page);
        const size_t out = g.items.size() - own;
        page.diagrams[0].about = counted(own, "function", "functions") + " with their code in this " + place.ir + (out ? ", and " + std::to_string(out) + " that they call from elsewhere (dashed)." : ".");
    } else {
        const bool flow = kind == IrGraphKind::kFlow;
        const IrFunction& fn = t.functions[function];
        page.title = (flow ? "Control flow: " : "Dominator tree: ") + cut(ir_function_name(fn), 60);
        page.heading = demangled(fn.name);
        if (fn.blocks.empty()) {
            page.diagrams.push_back({"", "", "No blocks are known in this function's " + place.ir + ".", {}});
            return page;
        }
        const u32 n = static_cast<u32>(fn.blocks.size());
        Edges to(n), from(n);
        for (u32 b = 0; b < n; ++b)
            for (const IrWay& w : fn.blocks[b].ways) to[b].push_back(w.to), from[w.to].push_back(b);
        g.up = dominator_forest(to, 0);
        const Edges down = children(g.up);
        // Which blocks are under which: each one's first and last place in the tree.
        const std::vector<u32> order = tree_order(g.up, down);
        std::vector<u32> place_in(n), under(n, 1);
        for (u32 k = 0; k < n; ++k) place_in[order[k]] = k;
        for (u32 k = n; k-- > 0;)
            if (g.up[order[k]] != order[k]) under[g.up[order[k]]] += under[order[k]];
        auto dominates = [&](u32 a, u32 b) { return place_in[b] >= place_in[a] && place_in[b] < place_in[a] + under[a]; };
        // A loop is what comes back to a block that dominates it.
        bool loops = false;
        std::vector<size_t> loop(n);
        for (u32 h = 0; h < n; ++h) {
            std::vector<u32> next;
            for (const u32 b : from[h])
                if (dominates(h, b)) next.push_back(b);
            if (next.empty()) continue;
            loops = true;
            std::set<u32> in{h};
            while (!next.empty()) {
                const u32 b = next.back();
                next.pop_back();
                if (in.insert(b).second)
                    for (const u32 a : from[b])
                        if (dominates(h, a)) next.push_back(a);
            }
            loop[h] = in.size();
        }
        for (u32 b = 0; b < n; ++b) {
            const IrBlock& block = fn.blocks[b];
            Item it;
            it.name = block.name;
            if (b == 0) it.kind = Item::kStart;
            const auto [of, first] = lines_of(block.at, block.end, &it.node);
            const DiagramPlace& own = it.node.lines[0];
            it.what = said(first);
            if (it.what.empty()) it.what = of.empty() ? counted(own.to - own.from + 1, "line", "lines") : (of.size() == 1 ? "line " : "lines ") + runs(of);
            std::string& about = it.node.about = block.name + kDot + counted(own.to - own.from + 1, "line", "lines");
            if (!of.empty()) about += std::string(" of the source's ") + runs(of);
            if (loop[b]) about += kDot + std::string("starts a loop of ") + counted(loop[b], "block", "blocks");
            if (under[b] > 1 && !flow) about += kDot + std::string("dominates ") + std::to_string(under[b] - 1) + " more";
            if (b && from[b].empty()) about += kDot + std::string("no way to it is written");
            if (at >= block.at && at != ~u64{0}) chosen = b;
            g.items.push_back(std::move(it));
        }
        if (at == ~u64{0} || at > fn.end) chosen = kNo;
        else if (chosen == kNo) chosen = 0;  // (its heading: where it starts)
        g.ways.resize(n);
        for (u32 b = 0; b < n; ++b) {
            if (flow)
                for (const IrWay& w : fn.blocks[b].ways) g.ways[b].push_back({w.to, w.when, dominates(w.to, b)});
            else
                for (const u32 d : down[b]) g.ways[b].push_back({d, {}, false});
        }
        if (!flow) g.direction = "LR";
        draw(g, chosen, &page);
        std::string& about = page.diagrams[0].about;
        about = counted(n, "block", "blocks") + " of " + place.ir + ". ";
        if (!flow) about += "Every path to a block goes through each of those that lead to it here.";
        else if (loops) about += "A thick line goes back to where a loop starts.";
    }
    if (page.diagrams.size() > 1)
        page.diagrams[0].about += (page.diagrams[0].about.ends_with(' ') ? "" : " ") + std::string("In groups, each a diagram of its own: Enter goes into one, Backspace back out.");
    return page;
}

}  // namespace blit

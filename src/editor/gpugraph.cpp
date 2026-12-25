#include "gpugraph.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>

#include "addrsrc.hpp"

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";

struct OpLook {
    const char *one, *many;
    const char *open, *close, *css;  // its box
};
constexpr std::array<OpLook, kGpuOps> kLooks{{
    {"kernel", "kernels", "[\"", "\"]", "kernel"},
    {"copy", "copies", "[/\"", "\"/]", "copy"},
    {"fill", "fills", "[/\"", "\"\\]", "copy"},
    {"draw", "draws", "[\"", "\"]", "draw"},
    {"host function", "host functions", "([\"", "\"])", "host"},
    {"wait or signal", "waits and signals", "{{\"", "\"}}", "wait"},
    {"memory operation", "memory operations", "[(\"", "\")]", ""},
    {"graph inside it", "graphs inside it", "[[\"", "\"]]", ""},
    {"empty node", "empty nodes", "(\"", "\")", ""},
    {"other node", "other nodes", "[\"", "\"]", ""},
}};
const OpLook& look(GpuOp op) { return kLooks[static_cast<size_t>(op)]; }

// (Outlines only: they read on a light and on a dark page.)
constexpr const char* kClasses =
    "    classDef kernel stroke:#3fb950,stroke-width:2px\n    classDef draw stroke:#a371f7,stroke-width:2px\n"
    "    classDef copy stroke:#388bfd,stroke-width:2px\n    classDef host stroke:#d29922,stroke-width:2px\n    classDef wait stroke:#e5484d,stroke-width:2px\n";

// More nodes than this and which arrows others say is not worked out (its table is this squared, in bits).
constexpr size_t kReachMost = 16384;

std::string cell(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '`' || c == '*' || c == '_' || c == '<' || c == '[' || c == ']' || c == '\\') out += '\\';
        out += c == '\n' ? ' ' : c;
    }
    return out;
}

std::string titled(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

// "3 kernels, 2 copies (12 MB)".
std::string counts(const GpuGraph& g, u32 part) {
    std::array<size_t, kGpuOps> n{};
    std::array<u64, kGpuOps> bytes{};
    for (const GpuGraphNode& v : g.nodes)
        if (v.part == part) ++n[static_cast<size_t>(v.op)], bytes[static_cast<size_t>(v.op)] += v.bytes;
    std::string out;
    for (size_t k = 0; k < kGpuOps; ++k)
        if (n[k]) out += (out.empty() ? "" : ", ") + fold_counted(n[k], kLooks[k].one, kLooks[k].many) + (bytes[k] ? " (" + graph_bytes(bytes[k]) + ")" : "");
    return out;
}

}  // namespace

std::string gpu_op_word(GpuOp op, size_t n) { return n == 1 ? look(op).one : look(op).many; }

std::string graph_bytes(u64 n) {
    static constexpr const char* kUnits[] = {"KB", "MB", "GB", "TB"};
    if (n < 1024) return std::to_string(n) + (n == 1 ? " byte" : " bytes");
    double d = static_cast<double>(n) / 1024;
    size_t u = 0;
    while (d >= 1023.95 && u + 1 < std::size(kUnits)) d /= 1024, ++u;
    char b[32];
    std::snprintf(b, sizeof b, d < 9.95 ? "%.1f" : "%.0f", d);
    std::string s = b;
    if (s.ends_with(".0")) s.resize(s.size() - 2);
    return s + " " + kUnits[u];
}

std::string gpu_kernel_name(std::string_view name) {
    std::string s = demangled(name);
    if (s.ends_with(".kd")) s.resize(s.size() - 3);  // (AMD's: the kernel's descriptor)
    // Its parameters: from the first ( outside <>, but for "(anonymous namespace)" and "operator()".
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '<') ++depth;
        else if (c == '>' && depth) --depth;
        else if (depth) continue;
        else if (c == ' ') from = i + 1;  // (after its return type)
        else if (c == '(') {
            if (s.compare(i, 21, "(anonymous namespace)") == 0) {
                i += 20;
                continue;
            }
            if (s.compare(i, 2, "()") == 0 && std::string_view(s).substr(0, i).ends_with("operator")) {
                ++i;
                continue;
            }
            return s.substr(from, i - from);
        }
    }
    return s;
}

GpuGraphShape gpu_graph_shape(const GpuGraph& g, u32 part) {
    GpuGraphShape out;
    const size_t n = g.nodes.size();
    std::vector<std::vector<u32>> to(n), from(n);
    for (const GpuGraphEdge& e : g.edges)
        if (g.nodes[e.from].part == part && e.from != e.to) to[e.from].push_back(e.to), from[e.to].push_back(e.from);
    // In an order they can run in, what follows a node as near to it as can be: a chain stays together.
    std::vector<size_t> left(n);
    std::vector<u32> ready;
    size_t all = 0;
    for (u32 v = static_cast<u32>(n); v-- > 0;) {
        if (g.nodes[v].part != part) continue;
        ++all;
        left[v] = from[v].size();
        if (!left[v]) ready.push_back(v);
    }
    std::vector<u32> level(n), before(n, ~0u);
    std::vector<size_t> across;
    while (!ready.empty()) {
        const u32 v = ready.back();
        ready.pop_back();
        out.order.push_back(v);
        if (across.size() <= level[v]) across.resize(level[v] + 1);
        ++across[level[v]];
        for (auto w = to[v].rbegin(); w != to[v].rend(); ++w) {
            if (level[v] + 1 > level[*w]) level[*w] = level[v] + 1, before[*w] = v;
            if (--left[*w] == 0) ready.push_back(*w);
        }
    }
    if (out.order.size() < all) {
        out.cyclic = true;
        std::vector<bool> had(n);
        for (const u32 v : out.order) had[v] = true;
        for (u32 v = 0; v < n; ++v)
            if (g.nodes[v].part == part && !had[v]) out.order.push_back(v);
    }
    for (const size_t w : across) out.widest = std::max(out.widest, w);
    if (!out.order.empty() && !out.cyclic) {
        u32 last = out.order[0];
        for (const u32 v : out.order)
            if (level[v] > level[last]) last = v;
        for (; last != ~0u; last = before[last]) out.longest.push_back(last);
        std::ranges::reverse(out.longest);
    }
    // An arrow is implied where another of the same node leads there too.
    out.implied.resize(g.edges.size());
    if (!out.cyclic && all <= kReachMost) {
        std::vector<u32> place(n);
        for (u32 k = 0; k < out.order.size(); ++k) place[out.order[k]] = k;
        const size_t words = (all + 63) / 64;
        std::vector<u64> reach(all * words);  // (of each, by its place: the places after it that it leads to)
        for (size_t k = all; k-- > 0;) {
            u64* own = &reach[k * words];
            for (const u32 w : to[out.order[k]]) {
                const size_t p = place[w];
                for (size_t i = p / 64; i < words; ++i) own[i] |= reach[p * words + i];
                own[p / 64] |= u64{1} << (p % 64);
            }
        }
        for (size_t e = 0; e < g.edges.size(); ++e) {
            const GpuGraphEdge& edge = g.edges[e];
            if (g.nodes[edge.from].part != part) continue;
            const size_t p = place[edge.to];
            out.implied[e] = std::ranges::any_of(to[edge.from], [&](u32 w) { return w != edge.to && (reach[place[w] * words + p / 64] >> (p % 64) & 1); });
        }
    }
    return out;
}

DiagramPage gpu_graph_page(const GpuGraph& g, const std::string& file, u64 tab, const std::string& name) {
    DiagramPage page;
    page.title = titled(g.kind) + ": " + name;
    page.heading = g.api + " " + g.kind + ": " + name;
    page.diagrams.resize(std::max<size_t>(1, g.parts.size()));
    std::string& md = page.details;
    md = "# " + cell(page.heading) + "\n\n";
    if (!g.note.empty()) md += cell(g.note) + "\n\n";
    if (g.nodes.empty()) {
        page.diagrams[0].why = g.note.empty() ? "It has no operations." : g.note;
        return page;
    }
    for (u32 p = 0; p < g.parts.size(); ++p) {
        const GpuGraphShape shape = gpu_graph_shape(g, p);
        DiagramPart& part = page.diagrams[p];
        part.name = g.parts[p].name;
        part.up = g.parts[p].up;
        std::string about = counts(g, p);
        if (shape.order.empty()) {
            part.why = "It has no operations.";
            continue;
        }
        if (shape.cyclic) about += ". Its arrows go in a circle, which no GPU could run: the file may be damaged";
        else if (shape.order.size() > 1) {
            about += ". The longest chain is " + std::to_string(shape.longest.size()) + " of " + std::to_string(shape.order.size()) + (shape.longest.size() > 1 ? " (thick)" : "");
            about += shape.widest > 1 ? ", " + std::to_string(shape.widest) + " side by side at the widest" : ", one after another";
        }
        about += ".";
        const size_t extra = static_cast<size_t>(std::ranges::count(shape.implied, true));
        if (extra) about += " Dotted: " + fold_counted(extra, "dependency", "dependencies") + " that others already give.";

        FoldGraph f;
        f.one = "operation", f.many = "operations";
        f.classes = kClasses;
        f.frames = g.frames;
        std::map<u32, u32> at;  // (the graph's node, its box)
        std::vector<u32> own;
        for (u32 v = 0; v < g.nodes.size(); ++v)
            if (g.nodes[v].part == p) at[v] = static_cast<u32>(own.size()), own.push_back(v);
        f.items.reserve(own.size());
        for (const u32 v : own) {
            const GpuGraphNode& n = g.nodes[v];
            FoldItem it;
            it.name = n.name, it.what = n.what, it.frame = n.frame;
            it.open = look(n.op).open, it.close = look(n.op).close, it.css = look(n.op).css;
            it.node.about = n.name + (n.what.empty() ? "" : kDot + n.what);
            for (const auto& [key, value] : n.fields) it.node.about += kDot + key + (value.empty() ? "" : " " + value);
            it.node.into = n.into;
            if (n.line) it.node.file = file, it.node.line = n.line;
            if (n.event >= 0) it.node.lines.push_back({tab, 0, 0, n.event});
            f.items.push_back(std::move(it));
        }
        std::map<std::pair<u32, u32>, bool> chain;
        for (size_t k = 0; k + 1 < shape.longest.size(); ++k) chain[{shape.longest[k], shape.longest[k + 1]}] = true;
        f.ways.resize(own.size());
        for (size_t e = 0; e < g.edges.size(); ++e) {
            const GpuGraphEdge& edge = g.edges[e];
            if (g.nodes[edge.from].part != p) continue;
            f.ways[at[edge.from]].push_back({at[edge.to], edge.label, chain.contains({edge.from, edge.to}) ? '=' : shape.implied[e] ? '.' : '-'});
        }
        f.rank.resize(own.size());
        for (u32 k = 0; k < shape.order.size(); ++k) f.rank[at[shape.order[k]]] = k;
        // Too many for one diagram: as many as fit, in the order they can run in.
        f.groups = [&](const FoldLevel& l) {
            std::vector<u32> first(l.holds.size()), order(l.holds.size()), group(l.holds.size());
            for (u32 b = 0; b < l.holds.size(); ++b) {
                first[b] = ~0u, order[b] = b;
                for (const u32 v : l.holds[b]) first[b] = std::min(first[b], f.rank[v]);
            }
            std::ranges::sort(order, {}, [&](u32 b) { return first[b]; });
            for (u32 k = 0; k < order.size(); ++k) group[order[k]] = k / static_cast<u32>(kFoldMost);
            return group;
        };
        const size_t had = page.diagrams.size();
        fold_draw(f, ~0u, &page, p);
        page.diagrams[p].about = about + (page.diagrams.size() > had ? " In groups, each a diagram of its own: Enter goes into one, Backspace back out." : "");

        // The same as a table: every node, in an order it can run in.
        md += "## " + cell(g.parts[p].name) + "\n\n" + cell(about) + "\n\n| | Operation | Size | After | |\n|--:|---|---|---|---|\n";
        std::vector<std::vector<u32>> after(own.size());
        for (const GpuGraphEdge& e : g.edges)
            if (g.nodes[e.from].part == p) after[at[e.to]].push_back(f.rank[at[e.from]] + 1);
        constexpr size_t kRows = 2000;
        for (size_t k = 0; k < std::min(kRows, shape.order.size()); ++k) {
            const GpuGraphNode& n = g.nodes[shape.order[k]];
            std::vector<u32>& b = after[at[shape.order[k]]];
            std::ranges::sort(b);
            std::string said, fields;
            for (const u32 x : b) said += (said.empty() ? "" : ", ") + std::to_string(x);
            for (const auto& [key, value] : n.fields) fields += (fields.empty() ? "" : ", ") + key + (value.empty() ? "" : " " + value);
            md += "| " + std::to_string(k + 1) + " | " + cell(n.name) + " | " + cell(n.what) + " | " + said + " | " + cell(fields) + " |\n";
        }
        if (shape.order.size() > kRows) md += "\nThe first " + std::to_string(kRows) + " of " + std::to_string(shape.order.size()) + ".\n";
        md += "\n";
    }
    return page;
}

}  // namespace blit

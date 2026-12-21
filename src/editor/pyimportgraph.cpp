#include "pyimportgraph.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>

namespace blit {

namespace {

std::string trim(std::string_view s) { return std::string(str_trim(s, " \t\r")); }

std::string cut(const std::string& m, int depth) {
    if (depth <= 0) return m;
    size_t at = 0;
    for (int i = 0; i < depth; ++i) {
        at = m.find('.', at);
        if (at == std::string::npos) return m;
        if (i + 1 < depth) ++at;
    }
    return m.substr(0, at);
}

// Whether `m` is `pkg` or in it.
bool under(const std::string& m, const std::string& pkg) { return m == pkg || (m.size() > pkg.size() && m.starts_with(pkg) && m[pkg.size()] == '.'); }

// A layer may be several modules on a line, "|" or ":" between them (import-linter's independent and non-independent siblings).
std::vector<std::string> siblings(const std::string& layer) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= layer.size()) {
        size_t bar = layer.find_first_of("|:", at);
        if (bar == std::string::npos) bar = layer.size();
        std::string m = trim(std::string_view(layer).substr(at, bar - at));
        if (!m.empty() && m.front() == '(' && m.back() == ')') m = m.substr(1, m.size() - 2);
        if (!m.empty()) out.push_back(m);
        at = bar + 1;
    }
    return out;
}

std::string mermaid_id(const std::string& m) {
    std::string id = "m";
    for (char c : m) id += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return id;
}

}  // namespace

std::vector<PyContract> py_contracts(std::string_view text, bool toml) {
    std::vector<PyContract> out;
    PyContract* cur = nullptr;
    std::string key;  // (a multi-line value's: INI's indented lines, TOML's array)
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string raw(text.substr(at, nl - at));
        at = nl + 1;
        std::string line = trim(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line[0] == '[') {
            key.clear();
            const bool contract = toml ? line == "[[tool.importlinter.contracts]]" : line.starts_with("[importlinter:contract:");
            if (contract) {
                out.emplace_back();
                cur = &out.back();
            } else {
                cur = nullptr;
            }
            continue;
        }
        if (!cur) continue;
        auto add = [&](const std::string& k, std::string v) {
            std::erase_if(v, [](char c) { return c == '"' || c == '\'' || c == ','; });
            v = trim(v);
            if (v.empty() || v == "[" || v == "]") return;
            if (k == "layers" || k == "containers") {
                if (k == "layers") cur->layers.push_back(v);
            } else if (k == "source_modules") {
                cur->sources.push_back(v);
            } else if (k == "forbidden_modules") {
                cur->forbidden.push_back(v);
            }
        };
        const size_t eq = line.find('=');
        const bool continued = (raw[0] == ' ' || raw[0] == '\t') && !key.empty();
        if (eq != std::string::npos && !continued) {
            key = trim(std::string_view(line).substr(0, eq));
            std::string v = trim(std::string_view(line).substr(eq + 1));
            if (key == "name") cur->name = v;
            else if (key == "type") cur->type = v;
            if (key == "name" || key == "type") {
                std::erase(cur->name, '"');
                std::erase(cur->type, '"');
                key.clear();
                continue;
            }
            // (A TOML array on one line: its items; else the lines that follow.)
            if (v.starts_with('[')) {
                const bool closed = v.ends_with(']');
                v = v.substr(1, v.size() - (closed ? 2 : 1));
                size_t s = 0;
                while (s <= v.size()) {
                    size_t c = v.find(',', s);
                    if (c == std::string::npos) c = v.size();
                    add(key, v.substr(s, c - s));
                    s = c + 1;
                }
                if (closed) key.clear();
            } else {
                add(key, v);
            }
            continue;
        }
        if (!key.empty()) {
            if (line == "]") {
                key.clear();
                continue;
            }
            add(key, line);
        }
    }
    return out;
}

PyGraph py_graph(const std::vector<PyImport>& imports, int depth, const std::vector<PyContract>& contracts) {
    PyGraph g;
    std::set<std::string> mods;
    for (const PyImport& i : imports) {
        const std::string a = cut(i.from, depth), b = cut(i.to, depth);
        mods.insert(a), mods.insert(b);
        if (a != b) g.edges[{a, b}].push_back(i);
    }
    g.modules.assign(mods.begin(), mods.end());
    // Tarjan's strongly connected components.
    std::map<std::string, std::vector<std::string>> next;
    for (const auto& [e, _] : g.edges) next[e.first].push_back(e.second);
    std::map<std::string, int> index, low;
    std::set<std::string> on;
    std::vector<std::string> stack;
    int counter = 0;
    std::function<void(const std::string&)> visit = [&](const std::string& v) {
        index[v] = low[v] = counter++;
        stack.push_back(v);
        on.insert(v);
        for (const std::string& w : next[v]) {
            if (!index.contains(w)) {
                visit(w);
                low[v] = std::min(low[v], low[w]);
            } else if (on.contains(w)) {
                low[v] = std::min(low[v], index[w]);
            }
        }
        if (low[v] == index[v]) {
            std::vector<std::string> comp;
            for (;;) {
                const std::string w = stack.back();
                stack.pop_back();
                on.erase(w);
                comp.push_back(w);
                if (w == v) break;
            }
            if (comp.size() > 1) {
                std::ranges::sort(comp);
                g.cycles.push_back(std::move(comp));
            }
        }
    };
    for (const std::string& m : g.modules)
        if (!index.contains(m)) visit(m);
    std::ranges::sort(g.cycles);
    // The contracts, on the imports whole (not at the depth).
    for (const PyContract& c : contracts) {
        if (c.type == "layers") {
            auto layer_of = [&](const std::string& m) -> int {
                for (size_t k = 0; k < c.layers.size(); ++k)
                    for (const std::string& s : siblings(c.layers[k]))
                        if (under(m, s)) return static_cast<int>(k);
                return -1;
            };
            for (const PyImport& i : imports) {
                const int a = layer_of(i.from), b = layer_of(i.to);
                if (a >= 0 && b >= 0 && a > b) g.broken.emplace_back(c.name, i);  // (a lower layer importing a higher one)
            }
        } else if (c.type == "forbidden") {
            for (const PyImport& i : imports) {
                const bool src = std::ranges::any_of(c.sources, [&](const std::string& s) { return under(i.from, s); });
                const bool bad = std::ranges::any_of(c.forbidden, [&](const std::string& s) { return under(i.to, s); });
                if (src && bad) g.broken.emplace_back(c.name, i);
            }
        }
    }
    return g;
}

DiagramPage py_graph_page(const PyGraph& g, const std::vector<PyContract>& contracts, int depth, const std::string& root) {
    DiagramPage page;
    page.title = "Python imports";
    page.heading = "Python imports";
    const std::string about = std::to_string(g.modules.size()) + " modules" + (depth > 0 ? " (packages to " + std::to_string(depth) + " levels)" : std::string()) + ", " +
                 std::to_string(g.edges.size()) + " imports between them, " + std::to_string(g.cycles.size()) + (g.cycles.size() == 1 ? " cycle" : " cycles") +
                 (g.cycles.empty() ? std::string(".") : ", their imports in red.");
    std::string& md = page.details;
    md = "# Python imports\n\n" + about + "\n\n";
    std::set<std::string> cyclic;
    for (const auto& c : g.cycles) cyclic.insert(c.begin(), c.end());
    DiagramPart part;
    if (g.modules.size() <= 80) {
        part.source = "graph LR\n";
        for (const std::string& m : g.modules) part.source += "  " + mermaid_id(m) + "[\"" + m + "\"]\n";
        size_t k = 0;
        std::string red;
        for (const auto& [e, why] : g.edges) {
            part.source += "  " + mermaid_id(e.first) + " --> " + mermaid_id(e.second) + "\n";
            if (cyclic.contains(e.first) && cyclic.contains(e.second)) red += (red.empty() ? "" : ",") + std::to_string(k);
            ++k;
        }
        if (!red.empty()) part.source += "  linkStyle " + red + " stroke:#d33\n";
    } else {
        part.why = "Too many to draw (" + std::to_string(g.modules.size()) + "): ask for fewer levels.";
    }
    page.diagrams.push_back(std::move(part));
    for (const std::string& m : g.modules) {  // (each module: what it imports, what imports it, where it first imports)
        size_t out = 0, in = 0;
        const PyImport* first = nullptr;
        for (const auto& [e, why] : g.edges) {
            if (e.first == m) {
                ++out;
                if (!first && !why.empty()) first = &why.front();
            }
            in += e.second == m;
        }
        page.nodes.push_back({0, mermaid_id(m), m + ": imports " + std::to_string(out) + ", imported by " + std::to_string(in) + (cyclic.contains(m) ? " \xC2\xB7 in a cycle" : ""),
                              first ? root + "/" + first->path : std::string(), first ? first->line : 0, -1});
    }
    auto link = [&](const PyImport& i) { return "[" + i.path + ":" + std::to_string(i.line) + "](" + root + "/" + i.path + "#L" + std::to_string(i.line) + ")"; };
    if (!g.cycles.empty()) {
        md += "## Cycles\n\nEach a set of modules that import each other, round: one of them is imported half made when the cycle is entered from another.\n\n";
        for (const auto& c : g.cycles) {
            md += "- **";
            for (size_t i = 0; i < c.size(); ++i) md += (i ? ", " : "") + c[i];
            md += "**:";
            size_t shown = 0;
            for (const auto& [e, why] : g.edges)
                if (std::ranges::find(c, e.first) != c.end() && std::ranges::find(c, e.second) != c.end() && shown < 8)
                    md += (shown++ ? "; " : " ") + e.first + " \xE2\x86\x92 " + e.second + " at " + link(why.front());
            md += "\n";
        }
        md += "\n";
    }
    if (!contracts.empty()) {
        md += "## Contracts\n\n";
        for (const PyContract& c : contracts) {
            size_t n = 0;
            for (const auto& [name, i] : g.broken) n += name == c.name;
            md += "- **" + (c.name.empty() ? c.type : c.name) + "** (" + c.type + "): " + (n == 0 ? std::string("kept") : "broken by " + std::to_string(n) + (n == 1 ? " import" : " imports")) + "\n";
            size_t shown = 0;
            for (const auto& [name, i] : g.broken)
                if (name == c.name && shown++ < 10) md += "  - " + i.from + " imports " + i.to + " at " + link(i) + "\n";
        }
        md += "\n";
    }
    return page;
}

}  // namespace blit

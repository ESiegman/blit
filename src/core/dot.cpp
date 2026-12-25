#include "dot.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <map>
#include <vector>

namespace blit {

namespace {

struct Lexer {
    std::string_view s;
    size_t at = 0;
    size_t from = 0;  // where the last token starts

    void space() {
        for (;;) {
            while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at]))) ++at;
            if (s.substr(at).starts_with("//") || (at < s.size() && s[at] == '#' && (at == 0 || s[at - 1] == '\n'))) {
                while (at < s.size() && s[at] != '\n') ++at;
            } else if (s.substr(at).starts_with("/*")) {
                const size_t end = s.find("*/", at + 2);
                at = end == std::string_view::npos ? s.size() : end + 2;
            } else {
                return;
            }
        }
    }
    // A token: an ID (word, number, "quoted", <html>), or one of {}[];,= -> --.
    // kind: 'i' an ID, else the punctuation's first character; 0 at the end.
    char next(std::string* text) {
        space();
        text->clear();
        const size_t start = from = at;
        if (at >= s.size()) return 0;
        const char c = s[at];
        if (s.substr(at).starts_with("->") || s.substr(at).starts_with("--")) {
            *text = std::string(s.substr(at, 2));
            at += 2;
            return '-';
        }
        if (c == '{' || c == '}' || c == '[' || c == ']' || c == ';' || c == ',' || c == '=' || c == ':') {
            ++at;
            *text = std::string(1, c);
            return c;
        }
        if (c == '"') {
            ++at;
            while (at < s.size() && s[at] != '"') {
                if (s[at] == '\\' && at + 1 < s.size()) {
                    if (s[at + 1] == '"') {
                        *text += '"';
                        at += 2;
                        continue;
                    }
                    if (s[at + 1] == '\n') {  // (a line continued)
                        at += 2;
                        continue;
                    }
                }
                *text += s[at++];
            }
            if (at < s.size()) ++at;  // (its closing quote; none in a file being written)
            // "a" + "b": one string
            const size_t keep = at;
            space();
            if (at < s.size() && s[at] == '+') {
                ++at;
                std::string more;
                const bool id = next(&more) == 'i';
                from = start;
                if (id) {
                    *text += more;
                    return 'i';
                }
            }
            at = keep;
            return 'i';
        }
        if (c == '<') {  // an HTML label: its text, the tags taken out
            int depth = 0;
            bool tag = false;
            while (at < s.size()) {
                const char h = s[at++];
                if (h == '<') {
                    if (++depth == 1) continue;
                    tag = true;
                    if (s.substr(at).starts_with("br") || s.substr(at).starts_with("BR")) *text += "\\n";
                    continue;
                }
                if (h == '>') {
                    tag = false;
                    if (--depth == 0) break;
                    continue;
                }
                if (!tag) *text += h;
            }
            return 'i';
        }
        while (at < s.size() && (std::isalnum(static_cast<unsigned char>(s[at])) || s[at] == '_' || s[at] == '.' || static_cast<unsigned char>(s[at]) >= 0x80)) *text += s[at++];
        if (text->empty()) {
            ++at;  // (something DOT has not: passed over)
            return '?';
        }
        return 'i';
    }
};

}  // namespace

const std::string& DotGraph::Node::attr(const std::string& key) const {
    static const std::string none;
    const auto it = attrs.find(key);
    return it == attrs.end() ? none : it->second;
}

bool dot_read(std::string_view dot, DotGraph* out, std::string* why) {
    using Attrs = std::map<std::string, std::string>;
    DotGraph& g = *out;
    g = {};
    Lexer lx{dot};
    std::string tok;
    char k = lx.next(&tok);
    if (k == 'i' && (tok == "strict" || tok == "STRICT")) k = lx.next(&tok);
    if (k != 'i' || (tok != "digraph" && tok != "graph" && tok != "DIGRAPH" && tok != "GRAPH")) return *why = "not a DOT graph (no graph or digraph)", false;
    k = lx.next(&tok);
    if (k == 'i') g.name = tok, k = lx.next(&tok);
    if (k != '{') return *why = "not a DOT graph (no {)", false;

    size_t lines_to = 0;
    unsigned lines = 1;
    auto line = [&] {  // (where the last token starts: asked in order)
        const size_t to = std::min(lx.from, dot.size());
        lines += static_cast<unsigned>(std::count(dot.begin() + static_cast<std::ptrdiff_t>(lines_to), dot.begin() + static_cast<std::ptrdiff_t>(std::max(lines_to, to)), '\n'));
        lines_to = std::max(lines_to, to);
        return lines;
    };
    std::map<std::string, size_t> by_id;
    std::vector<Attrs> node_defaults{{}}, edge_defaults{{}};
    std::vector<int> open;     // the blocks open, the innermost last: the subgraph each is in (-1: none)
    std::vector<bool> boxes;   // (and whether it is one, or a plain { }: its defaults its own, no box)
    auto node = [&](const std::string& id, unsigned at) -> size_t {
        const auto [it, fresh] = by_id.try_emplace(id, g.nodes.size());
        if (fresh) g.nodes.push_back({id, node_defaults.back(), at, open.empty() ? -1 : open.back()});
        return it->second;
    };
    // [a=b, c=d]
    auto attrs = [&](Attrs* to) {
        for (;;) {
            std::string key, value;
            char t = lx.next(&key);
            if (t == ']' || t == 0) return;
            if (t != 'i') continue;
            const size_t keep = lx.at;
            t = lx.next(&value);
            if (t == '=') {
                lx.next(&value);
                (*to)[key] = value;
            } else {
                lx.at = keep;
                (*to)[key] = "true";
            }
        }
    };
    // (An attribute of the graph, or of the subgraph being read.)
    auto of_graph = [&](const std::string& key, const std::string& v) {
        if (key == "rankdir") g.direction = v == "LR" || v == "RL" || v == "BT" ? v : "TD";
        else if (key != "label") return;
        else if (open.empty()) g.label = v;
        else if (boxes.back()) g.clusters[static_cast<size_t>(open.back())].label = v;  // (a plain { } has none)
    };
    // (A port after a node's name: passed over.)
    auto port = [&](char& t, std::string* text, size_t* keep) {
        for (int i = 0; i < 2 && t == ':'; ++i) {
            lx.next(text);
            *keep = lx.at;
            t = lx.next(text);
        }
    };

    for (;;) {
        k = lx.next(&tok);
        if (k == 0) break;
        if (k == '}') {
            if (open.empty()) break;
            if (boxes.back()) g.items.push_back({DotGraph::Item::kClose, 0});
            boxes.pop_back();
            open.pop_back();
            node_defaults.pop_back();
            edge_defaults.pop_back();
            continue;
        }
        if (k == '{') {
            open.push_back(open.empty() ? -1 : open.back());
            boxes.push_back(false);
            node_defaults.push_back(node_defaults.back());
            edge_defaults.push_back(edge_defaults.back());
            continue;
        }
        if (k != 'i') continue;
        const unsigned at = line();
        if (tok == "subgraph" || tok == "SUBGRAPH") {
            std::string id;
            char t = lx.next(&id);
            if (t == '{') id.clear();
            else t = lx.next(&tok);
            if (t != '{') continue;
            boxes.push_back(true);
            node_defaults.push_back(node_defaults.back());
            edge_defaults.push_back(edge_defaults.back());
            g.items.push_back({DotGraph::Item::kOpen, g.clusters.size()});
            const int parent = open.empty() ? -1 : open.back();
            open.push_back(static_cast<int>(g.clusters.size()));
            g.clusters.push_back({id, {}, parent, at});
            continue;
        }
        if (tok == "graph" || tok == "node" || tok == "edge") {
            const size_t keep = lx.at;
            std::string t2;
            if (lx.next(&t2) == '[') {
                Attrs a;
                attrs(&a);
                if (tok == "graph")
                    for (auto& [key, v] : a) of_graph(key, v);
                if (tok != "graph")
                    for (auto& [key, v] : a) (tok == "node" ? node_defaults : edge_defaults).back()[key] = v;
                continue;
            }
            lx.at = keep;
        }
        // ID = ID (a graph attribute), a node, or an edge.
        const std::string first = tok;
        size_t keep = lx.at;
        std::string t2;
        char n2 = lx.next(&t2);
        if (n2 == '=') {
            std::string v;
            lx.next(&v);
            of_graph(first, v);
            continue;
        }
        port(n2, &t2, &keep);
        std::vector<std::string> chain{first};
        std::string op;
        while (n2 == '-') {
            op = t2;
            std::string to;
            if (lx.next(&to) != 'i') break;
            chain.push_back(to);
            keep = lx.at;
            n2 = lx.next(&t2);
            port(n2, &t2, &keep);
        }
        Attrs a;
        if (n2 == '[') attrs(&a);
        else lx.at = keep;
        std::vector<size_t> named;
        for (const std::string& id : chain) {
            named.push_back(node(id, at));
            g.items.push_back({DotGraph::Item::kNode, named.back()});
        }
        if (chain.size() == 1) {  // a node, its attributes
            for (auto& [key, v] : a) g.nodes[named[0]].attrs[key] = v;
            continue;
        }
        Attrs e = edge_defaults.back();
        for (auto& [key, v] : a) e[key] = v;
        for (size_t i = 0; i + 1 < named.size(); ++i) {
            g.items.push_back({DotGraph::Item::kEdge, g.edges.size()});
            g.edges.push_back({named[i], named[i + 1], e, op != "--", at});
        }
    }
    if (g.nodes.empty()) return *why = "a graph with no nodes", false;
    return true;
}

std::string dot_to_mermaid(std::string_view dot, std::string* why, std::vector<DotNode>* listed) {
    DotGraph g;
    if (!dot_read(dot, &g, why)) return {};
    auto name = [](size_t i) { return "n" + std::to_string(i); };
    auto quote = [](const std::string& t) {
        std::string out;
        for (const char c : t) out += c == '"' ? std::string("#quot;") : c == '\n' ? std::string("\\n") : std::string(1, c);
        return out;
    };
    // The nodes first, each with its label and shape.
    std::string out = "flowchart " + g.direction + "\n";
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        const DotGraph::Node& n = g.nodes[i];
        const std::string &s = n.attr("shape"), &said_label = n.attr("label");
        std::string label = said_label.empty() || said_label == "\\N" ? n.id : said_label;
        if (s == "record" || s == "Mrecord") {  // ("{a|b}": its fields, a line each)
            std::string flat;
            for (const char c : label) flat += c == '|' ? std::string("\\n") : c == '{' || c == '}' ? std::string() : std::string(1, c);
            label = flat;
        }
        // (\l and \r end left- and right-justified lines: lines all the same here.)
        for (const char* j : {"\\l", "\\r"})
            for (size_t at; (at = label.find(j)) != std::string::npos;) label.replace(at, 2, "\\n");
        while (label.ends_with("\\n")) label.resize(label.size() - 2);
        const std::string q = "\"" + quote(label) + "\"";
        const std::string shaped = s == "box" || s == "rect" || s == "rectangle" || s == "square" || s == "record" || s == "Mrecord" || s == "plaintext" || s == "plain" || s == "note" || s == "tab" || s == "folder" || s == "component"
                                       ? "[" + q + "]"
                                   : s == "diamond" ? "{" + q + "}"
                                   : s == "circle" || s == "doublecircle" || s == "point" ? "((" + q + "))"
                                   : s == "hexagon" ? "{{" + q + "}}"
                                   : s == "cylinder" ? "[(" + q + ")]"
                                   : s == "parallelogram" ? "[/" + q + "/]"
                                                          : "(" + q + ")";  // (ellipse, DOT's own: rounded)
        out += "    " + name(i) + shaped + "\n";
        if (listed) {
            std::string said = label;
            for (size_t at; (at = said.find("\\n")) != std::string::npos;) said.replace(at, 2, " ");
            listed->push_back({n.id, said == n.id ? std::string() : said, n.line});
        }
    }
    // Then its subgraphs, those they name, and the edges.
    size_t depth = 0;
    for (const DotGraph::Item& it : g.items) {
        std::string l;
        switch (it.kind) {
            case DotGraph::Item::kOpen: {
                const DotGraph::Cluster& c = g.clusters[it.index];
                ++depth;
                l = "subgraph s" + std::to_string(it.index + 1) + "[\"" + quote(c.label.empty() ? (c.id.starts_with("cluster_") ? c.id.substr(8) : c.id) : c.label) + "\"]";
                break;
            }
            case DotGraph::Item::kClose: --depth, l = "end"; break;
            case DotGraph::Item::kNode:
                if (!depth) continue;
                l = name(it.index);
                break;
            case DotGraph::Item::kEdge: {
                const DotGraph::Edge& e = g.edges[it.index];
                const auto said = e.attrs.find("label");
                l = name(e.from) + (e.arrow ? " -->" : " ---") + (said == e.attrs.end() ? " " : "|" + quote(said->second) + "| ") + name(e.to);
                break;
            }
        }
        out += "    " + l + "\n";
    }
    return out;
}

}  // namespace blit

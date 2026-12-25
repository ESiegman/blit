#include "dot.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <vector>

namespace blit {

namespace {

struct Lexer {
    std::string_view s;
    size_t at = 0;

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
            ++at;
            // "a" + "b": one string
            const size_t keep = at;
            space();
            if (at < s.size() && s[at] == '+') {
                ++at;
                std::string more;
                if (next(&more) == 'i') {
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

struct Node {
    std::string id, label, shape;
    size_t at = 0;  // (where it is first named)
};

}  // namespace

std::string dot_to_mermaid(std::string_view dot, std::string* why, std::vector<DotNode>* listed) {
    Lexer lx{dot};
    std::string tok;
    char k = lx.next(&tok);
    if (k == 'i' && (tok == "strict" || tok == "STRICT")) k = lx.next(&tok);
    if (k != 'i' || (tok != "digraph" && tok != "graph" && tok != "DIGRAPH" && tok != "GRAPH")) return *why = "not a DOT graph (no graph or digraph)", std::string();
    k = lx.next(&tok);
    if (k == 'i') k = lx.next(&tok);  // (its name)
    if (k != '{') return *why = "not a DOT graph (no {)", std::string();

    std::vector<Node> nodes;
    std::map<std::string, size_t> by_id;
    std::vector<std::string> body;  // the flowchart's lines after its first
    std::string direction = "TD";
    std::vector<std::map<std::string, std::string>> node_defaults{{}};
    std::vector<std::map<std::string, std::string>> edge_defaults{{}};
    int subgraphs = 0;
    std::vector<bool> open;  // the blocks open, the innermost last: a subgraph (drawn), or a plain { } (its defaults its own, no box)
    auto node = [&](const std::string& id) -> size_t {
        auto [it, fresh] = by_id.try_emplace(id, nodes.size());
        if (fresh) {
            Node n{id, {}, node_defaults.back().contains("shape") ? node_defaults.back()["shape"] : std::string(), lx.at};
            if (node_defaults.back().contains("label")) n.label = node_defaults.back()["label"];
            nodes.push_back(std::move(n));
        }
        return it->second;
    };
    auto name = [](size_t i) { return "n" + std::to_string(i); };
    // [a=b, c=d]
    auto attrs = [&](std::map<std::string, std::string>* out) {
        for (;;) {
            std::string key, value;
            char t = lx.next(&key);
            if (t == ']' || t == 0) return;
            if (t == ',' || t == ';') continue;
            if (t != 'i') continue;
            const size_t keep = lx.at;
            t = lx.next(&value);
            if (t == '=') {
                lx.next(&value);
                (*out)[key] = value;
            } else {
                lx.at = keep;
                (*out)[key] = "true";
            }
        }
    };
    auto quote = [](std::string t) {
        std::string out;
        for (const char c : t) out += c == '"' ? std::string("#quot;") : std::string(1, c);
        return out;
    };

    std::vector<std::string> pending;  // an edge statement's nodes so far
    std::string edge_op;
    for (;;) {
        k = lx.next(&tok);
        if (k == 0) break;
        if (k == '}') {
            if (open.empty()) break;
            node_defaults.pop_back();
            edge_defaults.pop_back();
            if (open.back()) --subgraphs, body.push_back("end");
            open.pop_back();
            continue;
        }
        if (k == '{') {
            open.push_back(false);
            node_defaults.push_back(node_defaults.back());
            edge_defaults.push_back(edge_defaults.back());
            continue;
        }
        if (k == ';' || k == ',') continue;
        if (k != 'i') continue;
        if (tok == "subgraph" || tok == "SUBGRAPH") {
            std::string id, label;
            char t = lx.next(&id);
            if (t == '{') id.clear();
            else t = lx.next(&tok);
            if (t != '{') continue;
            ++subgraphs;
            open.push_back(true);
            node_defaults.push_back(node_defaults.back());
            edge_defaults.push_back(edge_defaults.back());
            // (Its label, said before its nodes: looked for at its top level.)
            const size_t from = lx.at;
            int depth = 0;
            size_t end = from;
            for (; end < dot.size(); ++end) {
                if (dot[end] == '{') ++depth;
                else if (dot[end] == '}' && depth-- == 0) break;
            }
            const std::string_view inner = dot.substr(from, end - from);
            if (const size_t l = inner.find("label"); l != std::string_view::npos) {
                Lexer sub{inner.substr(l + 5)};
                std::string v;
                if (sub.next(&v) == '=' && sub.next(&v) == 'i') label = v;
            }
            const std::string sid = "s" + std::to_string(subgraphs) + "_" + std::to_string(body.size());
            body.push_back("subgraph " + sid + "[\"" + quote(label.empty() ? (id.starts_with("cluster_") ? id.substr(8) : id) : label) + "\"]");
            continue;
        }
        if (tok == "graph" || tok == "node" || tok == "edge") {
            const size_t keep = lx.at;
            std::string t2;
            if (lx.next(&t2) == '[') {
                std::map<std::string, std::string> a;
                attrs(&a);
                if (tok == "node") for (auto& [key, v] : a) node_defaults.back()[key] = v;
                else if (tok == "edge") for (auto& [key, v] : a) edge_defaults.back()[key] = v;
                else if (a.contains("rankdir")) direction = a["rankdir"] == "LR" ? "LR" : a["rankdir"] == "RL" ? "RL" : a["rankdir"] == "BT" ? "BT" : "TD";
                continue;
            }
            lx.at = keep;
        }
        // ID = ID (a graph attribute), a node, or an edge.
        std::string first = tok;
        size_t keep = lx.at;
        std::string t2;
        char n2 = lx.next(&t2);
        if (n2 == '=') {
            std::string v;
            lx.next(&v);
            if (first == "rankdir") direction = v == "LR" ? "LR" : v == "RL" ? "RL" : v == "BT" ? "BT" : "TD";
            continue;
        }
        if (n2 == ':') {  // a port: passed over
            lx.next(&t2);
            keep = lx.at;
            n2 = lx.next(&t2);
            if (n2 == ':') {
                lx.next(&t2);
                keep = lx.at;
                n2 = lx.next(&t2);
            }
        }
        std::vector<std::string> chain{first};
        std::string op;
        while (n2 == '-') {
            op = t2;
            std::string to;
            if (lx.next(&to) != 'i') break;
            chain.push_back(to);
            keep = lx.at;
            n2 = lx.next(&t2);
            if (n2 == ':') {
                lx.next(&t2);
                keep = lx.at;
                n2 = lx.next(&t2);
            }
        }
        std::map<std::string, std::string> a;
        if (n2 == '[') attrs(&a);
        else lx.at = keep;
        if (subgraphs > 0)  // (each node it names in it: one of its, as a flowchart's subgraph has those it names)
            for (const std::string& id : chain) body.push_back(name(node(id)));
        if (chain.size() == 1) {  // a node, its attributes
            Node& n = nodes[node(first)];
            if (a.contains("label")) n.label = a["label"];
            if (a.contains("shape")) n.shape = a["shape"];
            continue;
        }
        std::map<std::string, std::string> e = edge_defaults.back();
        for (auto& [key, v] : a) e[key] = v;
        const std::string arrow = op == "--" ? (e.contains("label") ? "---|" : "---") : (e.contains("label") ? "-->|" : "-->");
        for (size_t i = 0; i + 1 < chain.size(); ++i) {
            const size_t x = node(chain[i]), y = node(chain[i + 1]);
            body.push_back(name(x) + " " + arrow + (e.contains("label") ? quote(e["label"]) + "| " : " ") + name(y));
        }
    }
    if (nodes.empty()) return *why = "a graph with no nodes", std::string();
    // The nodes first, each with its label and shape.
    std::string out = "flowchart " + direction + "\n";
    for (size_t i = 0; i < nodes.size(); ++i) {
        const Node& n = nodes[i];
        std::string label = n.label.empty() || n.label == "\\N" ? n.id : n.label;
        if (n.shape == "record" || n.shape == "Mrecord") {  // ("{a|b}": its fields, a line each)
            std::string flat;
            for (const char c : label) flat += c == '|' ? std::string("\\n") : c == '{' || c == '}' ? std::string() : std::string(1, c);
            label = flat;
        }
        // (\l and \r end left- and right-justified lines: lines all the same here.)
        for (const char* j : {"\\l", "\\r"})
            for (size_t at; (at = label.find(j)) != std::string::npos;) label.replace(at, 2, "\\n");
        while (label.ends_with("\\n")) label.resize(label.size() - 2);
        const std::string q = "\"" + quote(label) + "\"";
        const std::string& s = n.shape;
        std::string shaped = s == "box" || s == "rect" || s == "rectangle" || s == "square" || s == "record" || s == "Mrecord" || s == "plaintext" || s == "plain" || s == "note" || s == "tab" || s == "folder" || s == "component"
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
            listed->push_back({n.id, said == n.id ? std::string() : said, static_cast<unsigned>(1 + std::count(dot.begin(), dot.begin() + static_cast<std::ptrdiff_t>(std::min(n.at, dot.size())), '\n'))});
        }
    }
    for (const std::string& l : body) out += "    " + l + "\n";
    return out;
}

}  // namespace blit

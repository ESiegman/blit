// Flowcharts (graph, flowchart) and state diagrams, laid out in layers
// (Sugiyama's way, as Mermaid's own dagre does): nodes ranked so that
// edges go one way, ordered within their ranks to cross as little as they
// can, placed across in balance with their neighbours, and joined by
// smooth curves through points kept for them between the ranks (an
// edge's label is one of those points, with room for it). Subgraphs and
// composite states are laid out first, each as a block, and then take
// their place in the layout around them as one node; an edge that goes in
// or out of one passes through a port on its border, kept a way clear to
// the node inside.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

#include "diagram.hpp"

namespace blit {

namespace {

constexpr size_t kMostNodes = 1500, kMostEdges = 3000;
// Points laid out at most (nodes, subgraphs, and the points edges keep
// between ranks, in every level): an edge across many ranks keeps one at
// each, and a few thousand long ones made millions.
constexpr long long kMostPoints = 100'000;

// What an edge joins: a node (from 0), or a subgraph (cluster c is -(c + 2)).
int as_cluster(int c) { return -(c + 2); }
constexpr int kNowhere = -(1 << 30);  // (what item_of() says of a reference not in the level)
bool is_cluster(int ref) { return ref <= -2; }
int cluster_of(int ref) { return -ref - 2; }

enum Line : u8 { kSolid, kThick, kDotted, kInvisible };

struct Style {
    DiagramColour fill, stroke, text;
    float width = -1;  // Mermaid's pixels (at 16 pixel text)
    std::vector<float> dash;
    bool bold = false;
    // A line's, for what other languages say of its ends (a DiagramHead
    // each, 255 none said; the words beside them): linkStyle 0
    // arrow-start:diamond,arrow-end:triangle,text-end:"0..*".
    u8 head_from = 255, head_to = 255;
    std::string word_from, word_to;
    void over(const Style& o) {
        if (o.head_from != 255) head_from = o.head_from;
        if (o.head_to != 255) head_to = o.head_to;
        if (!o.word_from.empty()) word_from = o.word_from;
        if (!o.word_to.empty()) word_to = o.word_to;
        if (!o.fill.none()) fill = o.fill;
        if (!o.stroke.none()) stroke = o.stroke;
        if (!o.text.none()) text = o.text;
        if (o.width >= 0) width = o.width;
        if (!o.dash.empty()) dash = o.dash;
        bold = bold || o.bold;
    }
};

u8 head_named(std::string_view name) {
    static const struct {
        const char* name;
        u8 head;
    } kNames[] = {{"none", kHeadNone}, {"arrow", kHeadArrow}, {"open", kHeadOpen}, {"circle", kHeadCircle}, {"ring", kHeadRing}, {"cross", kHeadCross}, {"triangle", kHeadTriangle},
                  {"diamond", kHeadDiamond}, {"hollow-diamond", kHeadHollowDiamond}, {"box", kHeadBox}, {"hollow-box", kHeadHollowBox}, {"one", kHeadOne},
                  {"zero-or-one", kHeadZeroOrOne}, {"one-or-more", kHeadOneOrMore}, {"zero-or-more", kHeadZeroOrMore}};
    for (const auto& n : kNames)
        if (name == n.name) return n.head;
    return 255;
}

// CSS as Mermaid takes it: fill:#f9f,stroke:#333,stroke-width:4px,color:#fff,stroke-dasharray: 5 5.
Style parse_css(std::string_view css) {
    Style st;
    std::vector<std::string> parts;
    std::string cur;
    int depth = 0;
    bool quoted = false;
    for (const char c : css) {
        if (c == '"') quoted = !quoted;
        if (c == '(' && !quoted) ++depth;
        if (c == ')' && !quoted) --depth;
        if ((c == ',' || c == ';') && depth <= 0 && !quoted) {
            parts.push_back(cur), cur.clear();
            continue;
        }
        cur += c;
    }
    parts.push_back(cur);
    std::string last;
    for (const std::string& part : parts) {
        const size_t colon = part.find(':');
        if (colon == std::string::npos) {
            if (last == "stroke-dasharray") {  // (5,5: the comma split it)
                const float v = std::strtof(std::string(diagram_trim(part)).c_str(), nullptr);
                if (v >= 0 && v < 1000) st.dash.push_back(v);
            }
            continue;
        }
        const std::string key = diagram_lower(diagram_trim(std::string_view(part).substr(0, colon)));
        std::string_view value = diagram_trim(std::string_view(part).substr(colon + 1));
        if (value.ends_with("!important")) value = diagram_trim(value.substr(0, value.size() - 10));
        last = key;
        if (key == "fill" || key == "background" || key == "background-color") diagram_colour(value, &st.fill);
        else if (key == "stroke" || key == "border-color") diagram_colour(value, &st.stroke);
        else if (key == "color") diagram_colour(value, &st.text);
        else if (key == "stroke-width" || key == "border-width") {
            const float v = std::strtof(std::string(value).c_str(), nullptr);
            if (v >= 0 && v < 100) st.width = v;
        } else if (key == "stroke-dasharray") {
            std::string v(value);
            for (char& c : v)
                if (c == ',') c = ' ';
            const char* p = v.c_str();
            for (;;) {
                char* end = nullptr;
                const float x = std::strtof(p, &end);
                if (end == p) break;
                if (x >= 0 && x < 1000) st.dash.push_back(x);
                p = end;
            }
        } else if (key == "arrow-start") {
            st.head_from = head_named(value);
        } else if (key == "arrow-end") {
            st.head_to = head_named(value);
        } else if (key == "text-start") {
            st.word_from = diagram_label(value).front();
        } else if (key == "text-end") {
            st.word_to = diagram_label(value).front();
        } else if (key == "font-weight") {
            st.bold = value == "bold" || (value.size() >= 3 && value[0] >= '6');
        }
    }
    return st;
}

struct Node {
    std::string id;
    std::vector<std::string> lines;
    u8 shape = kShapeRect;
    bool given = false;  // its text or shape was said (not only its name used)
    bool dead = false;   // its name turned out to be a subgraph's
    int cluster = -1;    // the innermost subgraph it is in
    std::vector<std::string> classes;
    Style style;
    int note_of = -1;  // a note: what it is beside
    bool note_left = false;
    std::string beside;  // (its name, until all are known)
    float loop_room = 0;  // across, after it: its loops' (edges from it to itself) and their labels'
    float loop_back = 0;  // (before it, and how far from its middle along the ranks: the loops of a kind that draws its own, layered_loops())
    float loop_along = 0;
    float end_room = 0;  // how far out of it along the ranks its edges' ends reach (diagram_layered's kinds)
    bool fixed = false;  // its size given (by a kind that draws its own: diagram_layered)
    float w = 0, h = 0;  // laid out: its size, and its middle (in its level's box, then in the whole)
    float x = 0, y = 0;
};

struct Seg {
    int level = -1, depth = 0;
    std::vector<DiagramVec> pts;
    std::vector<DiagramVec> keep;  // (points straightening must keep: past a title)
};

struct Edge {
    int from = 0, to = 0;
    std::vector<std::string> label;
    u8 line = kSolid, head_from = kHeadNone, head_to = kHeadArrow;
    int minlen = 1;
    Style style;
    // Laid out: its ends in the order of the ranks (a to b), whether that
    // is backwards, the direction of the level it is in, and its parts in
    // each level it passes through (in their boxes).
    int a = 0, b = 0;
    bool reversed = false, laid = false;
    bool own = false;  // between a subgraph and what is in it (through a port of its own)
    int loop = 0;      // a loop: which of its item's (each round the one before)
    char dir = 'D';
    Seg mid;
    std::vector<Seg> out_a, in_b;
    int label_level = -1;
    DiagramVec label_at;
    float label_w = 0, label_h = 0;
    // A loop (from a node to itself): how far its ends run straight out of
    // the node, how wide they are across (half; < 0: an arrowhead's), and
    // how much more the words beside them take (diagram_layered's kinds).
    float end_reach = 0, end_half = -1, end_word = 0;
};

struct Cluster {
    std::string id;
    std::vector<std::string> title;
    int parent = -1;
    char dir = 0;  // its own direction, if it says one
    Style style;
    std::vector<std::string> classes;
    bool state = false;  // a composite state (drawn with its name in a band)
    float loop_room = 0;  // as a node's
    float title_x = -1;   // the middle of its title, across its box (-1: the box's middle)
    float x = 0, y = 0, w = 0, h = 0;  // its box: in its parent's box, then in the whole
};

struct Graph {
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<Cluster> clusters;
    std::map<std::string, int> ids, cluster_ids;
    std::map<std::string, Style> classes;
    std::vector<std::pair<std::vector<std::string>, std::string>> class_of;  // class a,b name: applied once all are known
    std::vector<std::pair<std::string, Style>> styles;  // style id css
    std::vector<std::pair<std::vector<int>, Style>> link_styles;
    Style link_default;
    char dir = 'D';
    bool state = false;
    bool layered = false;  // a kind that draws its own boxes (diagram_layered): its loops are layered_loops()'
    float sep = 1;  // the gaps between nodes and between ranks, times this

    int node(const std::string& id, int cluster) {
        if (const auto it = ids.find(id); it != ids.end()) {
            Node& n = nodes[static_cast<size_t>(it->second)];
            if (n.cluster < 0 && cluster >= 0) n.cluster = cluster;  // (named inside a subgraph: it is in it)
            return it->second;
        }
        Node n;
        n.id = id;
        n.lines = {id};
        n.cluster = cluster;
        nodes.push_back(std::move(n));
        return ids[id] = static_cast<int>(nodes.size()) - 1;
    }
};

char direction(std::string_view d) {
    const std::string l = diagram_lower(diagram_trim(d));
    return l.starts_with("lr") ? 'R' : l.starts_with("rl") ? 'L' : l.starts_with("bt") ? 'U' : 'D';
}

// linkStyle lines, on the edges they number.
void link_styles(Graph& g) {
    for (const auto& [which, css] : g.link_styles)
        for (const int n : which)
            if (n >= 0 && static_cast<size_t>(n) < g.edges.size()) g.edges[static_cast<size_t>(n)].style.over(css);
}

// linkStyle 0,2 stroke:red (or default): kept until the edges are known.
void link_style_line(Graph& g, std::string_view s) {
    std::string_view rest = diagram_trim(s.substr(10));
    const size_t sp = rest.find(' ');
    if (sp == std::string_view::npos) return;
    const Style css = parse_css(rest.substr(sp + 1));
    const std::string_view which = rest.substr(0, sp);
    if (diagram_lower(which) == "default") return g.link_default.over(css);
    std::vector<int> nums;
    for (size_t at = 0; at <= which.size();) {
        const size_t c = std::min(which.find(',', at), which.size());
        if (c > at) nums.push_back(std::atoi(std::string(which.substr(at, c - at)).c_str()));
        at = c + 1;
    }
    g.link_styles.push_back({nums, css});
}

// ---------------------------------------------------------------- flowcharts

bool id_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == ':' || static_cast<unsigned char>(c) >= 0x80; }

// Mermaid's newer shapes by name: A@{ shape: diam, label: "..." }.
u8 shape_named(std::string_view name) {
    static const struct {
        const char* name;
        u8 shape;
    } kNames[] = {{"rect", kShapeRect},           {"rectangle", kShapeRect},       {"proc", kShapeRect},          {"process", kShapeRect},
                  {"rounded", kShapeRound},       {"event", kShapeRound},          {"stadium", kShapeStadium},     {"pill", kShapeStadium},
                  {"terminal", kShapeStadium},    {"subproc", kShapeSubroutine},   {"subprocess", kShapeSubroutine}, {"subroutine", kShapeSubroutine},
                  {"fr-rect", kShapeSubroutine},  {"framed-rectangle", kShapeSubroutine}, {"cyl", kShapeCylinder}, {"cylinder", kShapeCylinder},
                  {"database", kShapeCylinder},   {"db", kShapeCylinder},          {"circle", kShapeCircle},      {"circ", kShapeCircle},
                  {"dbl-circ", kShapeDoubleCircle}, {"double-circle", kShapeDoubleCircle}, {"diam", kShapeDiamond}, {"diamond", kShapeDiamond},
                  {"decision", kShapeDiamond},    {"question", kShapeDiamond},     {"hex", kShapeHexagon},        {"hexagon", kShapeHexagon},
                  {"prepare", kShapeHexagon},     {"lean-r", kShapeLeanRight},     {"lean-right", kShapeLeanRight}, {"in-out", kShapeLeanRight},
                  {"lean-l", kShapeLeanLeft},     {"lean-left", kShapeLeanLeft},   {"out-in", kShapeLeanLeft},    {"trap-b", kShapeTrapezoid},
                  {"trapezoid-bottom", kShapeTrapezoid}, {"priority", kShapeTrapezoid}, {"trap-t", kShapeTrapezoidAlt}, {"trapezoid-top", kShapeTrapezoidAlt},
                  {"manual", kShapeTrapezoidAlt}, {"odd", kShapeAsymmetric},      {"flag", kShapeAsymmetric},     {"sm-circ", kShapeStart},
                  {"small-circle", kShapeStart},  {"start", kShapeStart},          {"fr-circ", kShapeEnd},        {"stop", kShapeEnd},
                  {"framed-circle", kShapeEnd},   {"fork", kShapeBar},             {"join", kShapeBar},           {"choice", kShapeDiamond},
                  {"ellipse", kShapeEllipse},     {"oval", kShapeEllipse},         {"component", kShapeComponent}, {"folder", kShapeFolder},
                  {"package", kShapeFolder},      {"cloud", kShapeCloud},          {"queue", kShapeQueue},        {"h-cyl", kShapeQueue},
                  {"das", kShapeQueue},           {"horizontal-cylinder", kShapeQueue}, {"doc", kShapeDocument},  {"document", kShapeDocument},
                  {"page", kShapePage},           {"file", kShapePage},            {"cube", kShapeCube},          {"person", kShapePerson},
                  {"bow-rect", kShapeStored},     {"stored-data", kShapeStored},   {"step", kShapeStep},          {"callout", kShapeCallout},
                  {"st-rect", kShapeStack},       {"procs", kShapeStack},          {"processes", kShapeStack},    {"text", kShapeText},
                  {"table", kShapeTable},         {"actor", kShapeActor},          {"interface", kShapeInterface}, {"boundary", kShapeBoundary},
                  {"control", kShapeControl},     {"entity", kShapeEntity},        {"note", kShapeNote}};
    const std::string l = diagram_lower(diagram_trim(name));
    for (const auto& n : kNames)
        if (l == n.name) return n.shape;
    return kShapeRect;
}

// A node (its name, and its shape and text if they follow) at s[i].
bool parse_node(std::string_view s, size_t& i, Graph& g, int cluster, int* out, std::string* err) {
    while (i < s.size() && s[i] == ' ') ++i;
    const size_t start = i;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '-' && i + 1 < s.size() && (s[i + 1] == '-' || s[i + 1] == '.' || s[i + 1] == '>')) break;
        if (id_char(c) || (c == '-' && i > start)) ++i;
        else break;
    }
    if (i == start) {
        *err = "a node's name is wanted at \"" + std::string(s.substr(start, 12)) + "\"";
        return false;
    }
    std::string id(s.substr(start, i - start));
    std::vector<std::string> classes;
    if (const size_t cls = id.find(":::"); cls != std::string::npos) {
        classes.push_back(id.substr(cls + 3));
        id.resize(cls);
    }
    const int n = g.node(id, cluster);
    Node& nd = g.nodes[static_cast<size_t>(n)];
    struct Opener {
        const char* open;
        const char* close;
        u8 shape;
    };
    static const Opener kOpeners[] = {{"(((", ")))", kShapeDoubleCircle}, {"((", "))", kShapeCircle},  {"([", "])", kShapeStadium},  {"[[", "]]", kShapeSubroutine},
                                      {"[(", ")]", kShapeCylinder},       {"{{", "}}", kShapeHexagon}, {"[/", "/]", kShapeLeanRight}, {"[\\", "\\]", kShapeLeanLeft},
                                      {"[/", "\\]", kShapeTrapezoid},     {"[\\", "/]", kShapeTrapezoidAlt}, {"[", "]", kShapeRect}, {"(", ")", kShapeRound},
                                      {"{", "}", kShapeDiamond},          {">", "]", kShapeAsymmetric}};
    if (s.substr(i).starts_with("@{")) {  // A@{ shape: ..., label: "..." }
        size_t close = i;  // (its }, outside quotes)
        for (bool quoted = false; close < s.size() && (quoted || s[close] != '}'); ++close)
            if (s[close] == '"') quoted = !quoted;
        if (close >= s.size()) {
            *err = "a } is wanted after \"" + std::string(s.substr(i, 12)) + "\"";
            return false;
        }
        const std::string_view body = s.substr(i + 2, close - i - 2);
        size_t at = 0;
        while (at < body.size()) {
            const size_t colon = body.find(':', at);
            if (colon == std::string_view::npos) break;
            const std::string key = diagram_lower(diagram_trim(body.substr(at, colon - at)));
            size_t end = colon + 1;
            while (end < body.size() && body[end] == ' ') ++end;
            if (end < body.size() && body[end] == '"') end = body.find('"', end + 1);
            end = end == std::string_view::npos ? body.size() : body.find(',', end);
            if (end == std::string_view::npos) end = body.size();
            const std::string_view value = diagram_trim(body.substr(colon + 1, end - colon - 1));
            if (key == "shape") {
                nd.shape = shape_named(value), nd.given = true;
                if (nd.shape == kShapeStart || nd.shape == kShapeEnd || nd.shape == kShapeBar || value == "choice") nd.lines.clear();  // (marks, with no words)
            }
            // (a note, beside another node or a subgraph)
            if (key == "beside") nd.beside = std::string(value);
            if (key == "side") nd.note_left = value == "left";
            if (key == "label") nd.lines = diagram_label(value), nd.given = true;
            at = end + 1;
        }
        i = close + 1;
    }
    // (Of the shapes that open so, the one that closes first: [/a\] is a
    // trapezoid even when a /] comes later in the line.)
    const Opener* best = nullptr;
    size_t best_end = std::string_view::npos, best_from = 0;
    for (const Opener& o : kOpeners) {
        if (!s.substr(i).starts_with(o.open)) continue;
        if (best && std::string_view(o.open).size() < std::string_view(best->open).size()) break;
        const size_t from = i + std::string_view(o.open).size();
        size_t end;
        if (from < s.size() && s[from] == '"') {
            const size_t q = s.find('"', from + 1);
            if (q == std::string_view::npos) break;
            end = s.find(o.close, q + 1);
        } else {
            end = s.find(o.close, from);
        }
        if (end < best_end) best = &o, best_end = end, best_from = from;
    }
    if (best) {
        nd.lines = diagram_label(s.substr(best_from, best_end - best_from));
        nd.shape = best->shape;
        nd.given = true;
        i = best_end + std::string_view(best->close).size();
    }
    if (s.substr(i).starts_with(":::")) {
        i += 3;
        const size_t from = i;
        while (i < s.size() && (id_char(s[i]) || s[i] == '-')) ++i;
        classes.emplace_back(s.substr(from, i - from));
    }
    for (std::string& c : classes)
        if (!c.empty()) g.nodes[static_cast<size_t>(n)].classes.push_back(std::move(c));
    *out = n;
    return true;
}

// An arrow at s[i] (with what it says, if it says anything).
bool parse_edge(std::string_view s, size_t& i, Edge* e) {
    while (i < s.size() && s[i] == ' ') ++i;
    size_t j = i;
    // (an edge's own name, e1@-->, is passed over)
    for (size_t k = j; k < s.size() && k < j + 40; ++k) {
        if (s[k] == '@' && k > j && k + 1 < s.size() && std::string_view("-=~<ox").find(s[k + 1]) != std::string_view::npos) {
            j = k + 1;
            break;
        }
        if (!id_char(s[k]) && s[k] != '_') break;
    }
    if (j < s.size() && (s[j] == '<' || ((s[j] == 'o' || s[j] == 'x') && j + 1 < s.size() && (s[j + 1] == '-' || s[j + 1] == '=')))) {
        e->head_from = s[j] == '<' ? kHeadArrow : s[j] == 'o' ? kHeadCircle : kHeadCross;
        ++j;
    }
    if (j + 1 >= s.size() || std::string_view("-=~").find(s[j]) == std::string_view::npos) return false;
    // "-- text -->", "-. text .->", "== text ==>": the text between.
    const std::string_view two = s.substr(j, 2);
    bool dotted_text = false;
    std::string label;
    if ((two == "--" || two == "-." || two == "==") && j + 2 < s.size() && s[j + 2] == ' ') {
        const std::string_view ends = two == "--" ? "--" : two == "-." ? ".-" : "==";
        const size_t close = s.find(ends, j + 3);
        if (close != std::string_view::npos && close > j + 3) {
            label = std::string(diagram_trim(s.substr(j + 2, close - j - 2)));
            j = close;
            if (two == "-.") ++j, dotted_text = true;  // (".-": the dot)
        }
    }
    const size_t body = j;
    while (j < s.size() && std::string_view("-=.~").find(s[j]) != std::string_view::npos) ++j;
    const std::string_view run = s.substr(body, j - body);
    if (run.size() < 2 && !(run == "-" && !label.empty())) return false;
    const bool thick = run.find('=') != std::string_view::npos;
    const bool dotted = dotted_text || run.find('.') != std::string_view::npos;
    e->line = run.find('~') != std::string_view::npos ? kInvisible : thick ? kThick : dotted ? kDotted : kSolid;
    e->head_to = kHeadNone;
    if (j < s.size() && (s[j] == '>' || ((s[j] == 'o' || s[j] == 'x') && (j + 1 >= s.size() || !id_char(s[j + 1]))))) {
        e->head_to = s[j] == '>' ? kHeadArrow : s[j] == 'o' ? kHeadCircle : kHeadCross;
        ++j;
    }
    // How long it is: each dash (dot, for a dotted one) more than the
    // fewest adds a rank.
    if (dotted) e->minlen = std::max<int>(1, static_cast<int>(std::count(run.begin(), run.end(), '.')));
    else e->minlen = std::max(1, static_cast<int>(run.size()) - (e->head_to != kHeadNone ? 1 : 2));
    e->minlen = std::min(e->minlen, 8);
    while (j < s.size() && s[j] == ' ') ++j;
    if (j < s.size() && s[j] == '|') {
        const size_t close = s.find('|', j + 1);
        if (close != std::string_view::npos) {
            label = std::string(diagram_trim(s.substr(j + 1, close - j - 1)));
            j = close + 1;
        }
    }
    if (!label.empty()) e->label = diagram_label(label);
    i = j;
    return true;
}

bool parse_flowchart(const std::vector<std::string>& st, Graph& g, std::string* err) {
    {
        const std::string& head = st[0];
        const size_t sp = head.find(' ');
        g.dir = sp == std::string::npos ? 'D' : direction(std::string_view(head).substr(sp + 1));
    }
    std::vector<int> open;  // the subgraphs being read
    for (size_t k = 1; k < st.size(); ++k) {
        const std::string_view s = st[k];
        const std::string l = diagram_lower(s);
        const int cluster = open.empty() ? -1 : open.back();
        auto fail = [&](const std::string& why) {
            *err = "line " + std::to_string(k + 1) + ": " + why;
            return false;
        };
        if (l == "end") {
            if (!open.empty()) open.pop_back();
            continue;
        }
        if (l.starts_with("click ") || l.starts_with("acctitle") || l.starts_with("accdescr") || l.starts_with("title ")) continue;
        if (l.starts_with("direction ")) {
            if (cluster >= 0) g.clusters[static_cast<size_t>(cluster)].dir = direction(l.substr(10));
            else g.dir = direction(l.substr(10));
            continue;
        }
        if (l.starts_with("classdef ")) {
            std::string_view rest = diagram_trim(s.substr(9));
            const size_t sp = rest.find(' ');
            const Style css = parse_css(sp == std::string_view::npos ? std::string_view() : rest.substr(sp + 1));
            std::string_view names = rest.substr(0, sp);
            for (size_t at = 0; at <= names.size();) {
                const size_t c = std::min(names.find(',', at), names.size());
                if (c > at) g.classes[std::string(diagram_trim(names.substr(at, c - at)))].over(css);
                at = c + 1;
            }
            continue;
        }
        if (l.starts_with("class ")) {
            std::string_view rest = diagram_trim(s.substr(6));
            const size_t sp = rest.rfind(' ');
            if (sp == std::string_view::npos) continue;
            std::vector<std::string> ids;
            const std::string_view list = rest.substr(0, sp);
            for (size_t at = 0; at <= list.size();) {
                const size_t c = std::min(list.find(',', at), list.size());
                if (c > at) ids.emplace_back(diagram_trim(list.substr(at, c - at)));
                at = c + 1;
            }
            g.class_of.push_back({ids, std::string(diagram_trim(rest.substr(sp + 1)))});
            continue;
        }
        if (l.starts_with("style ")) {
            std::string_view rest = diagram_trim(s.substr(6));
            const size_t sp = rest.find(' ');
            if (sp != std::string_view::npos) g.styles.push_back({std::string(rest.substr(0, sp)), parse_css(rest.substr(sp + 1))});
            continue;
        }
        if (l.starts_with("linkstyle ")) {
            link_style_line(g, s);
            continue;
        }
        if (l == "subgraph" || l.starts_with("subgraph ")) {
            if (open.size() >= static_cast<size_t>(kDiagramDeepest)) return fail("subgraphs nested too deeply");
            // subgraph id, subgraph id [title], subgraph id["title"], subgraph "title", subgraph a title
            std::string_view rest = diagram_trim(s.substr(8));
            Cluster c;
            c.parent = cluster;
            const size_t bracket = rest.find('[');
            if (rest.starts_with('"')) {
                c.title = diagram_label(rest);
                c.id = c.title.empty() ? std::string() : c.title[0];
            } else if (bracket != std::string_view::npos && rest.ends_with(']')) {
                c.id = std::string(diagram_trim(rest.substr(0, bracket)));
                c.title = diagram_label(rest.substr(bracket + 1, rest.size() - bracket - 2));
            } else {
                c.id = std::string(rest);
                c.title = {std::string(rest)};
            }
            if (c.id.empty()) c.id = "subgraph" + std::to_string(g.clusters.size() + 1);
            if (const size_t cls = c.id.find(":::"); cls != std::string::npos) {
                c.classes.push_back(c.id.substr(cls + 3));
                c.id.resize(cls);
            }
            g.clusters.push_back(std::move(c));
            const int at = static_cast<int>(g.clusters.size()) - 1;
            g.cluster_ids.emplace(g.clusters.back().id, at);
            open.push_back(at);
            continue;
        }
        size_t i = 0;
        std::vector<int> left;
        auto group = [&](std::vector<int>& out) {
            out.clear();
            for (;;) {
                int n = 0;
                if (!parse_node(s, i, g, cluster, &n, err)) return false;
                out.push_back(n);
                while (i < s.size() && s[i] == ' ') ++i;
                if (i < s.size() && s[i] == '&') {
                    ++i;
                    continue;
                }
                return true;
            }
        };
        if (!group(left)) return fail(*err);
        for (;;) {
            while (i < s.size() && s[i] == ' ') ++i;
            if (i >= s.size()) break;
            Edge e;
            if (!parse_edge(s, i, &e)) return fail("an arrow is wanted at \"" + std::string(s.substr(i, 12)) + "\"");
            std::vector<int> right;
            if (!group(right)) return fail(*err);
            for (const int a : left)
                for (const int b : right) {
                    Edge ed = e;
                    ed.from = a, ed.to = b;
                    g.edges.push_back(std::move(ed));
                }
            left = right;
        }
        if (g.nodes.size() > kMostNodes || g.edges.size() > kMostEdges) return fail("too large to draw");
    }
    // Names that are subgraphs': an edge to one goes to its box.
    std::vector<int> as(g.nodes.size(), -1);
    for (size_t n = 0; n < g.nodes.size(); ++n)
        if (const auto it = g.cluster_ids.find(g.nodes[n].id); it != g.cluster_ids.end() && !g.nodes[n].given) {
            as[n] = as_cluster(it->second);
            g.nodes[n].dead = true;
        }
    for (Edge& e : g.edges) {
        if (e.from >= 0 && as[static_cast<size_t>(e.from)] != -1) e.from = as[static_cast<size_t>(e.from)];
        if (e.to >= 0 && as[static_cast<size_t>(e.to)] != -1) e.to = as[static_cast<size_t>(e.to)];
    }
    for (Node& n : g.nodes) {
        if (n.beside.empty() || n.beside == n.id) continue;
        if (const auto c = g.cluster_ids.find(n.beside); c != g.cluster_ids.end()) {
            n.note_of = as_cluster(c->second), n.cluster = g.clusters[static_cast<size_t>(c->second)].parent;
        } else if (const auto it = g.ids.find(n.beside); it != g.ids.end()) {
            n.note_of = it->second, n.cluster = g.nodes[static_cast<size_t>(it->second)].cluster;
        }
    }
    link_styles(g);
    return true;
}

// ---------------------------------------------------------------- state diagrams

bool parse_state(const std::vector<std::string>& st, Graph& g, std::string* err) {
    g.state = true;
    // Composite states first: a transition may name one before its block.
    std::set<std::string> composites;
    for (size_t k = 1; k < st.size(); ++k) {
        std::string_view s = st[k];
        if (!diagram_lower(s).starts_with("state ") || !s.ends_with('{')) continue;
        std::string_view rest = diagram_trim(s.substr(6, s.size() - 7));
        if (rest.starts_with('"')) {
            const size_t q = rest.find('"', 1);
            rest = q == std::string_view::npos ? std::string_view() : diagram_trim(rest.substr(q + 1));
            if (diagram_lower(rest).starts_with("as ")) rest = diagram_trim(rest.substr(3));
        }
        if (!rest.empty()) composites.emplace(rest);
    }
    std::vector<int> open;
    std::map<int, int> starts, ends;  // each scope's [*] (the whole is -1)
    auto scope = [&] { return open.empty() ? -1 : open.back(); };
    // (A composite is within the scope it is first named in, which may
    // itself be within one first named elsewhere: how deep it is goes by
    // those, not by the blocks open.)
    bool deep = false;
    auto composite = [&](const std::string& name) {
        if (const auto it = g.cluster_ids.find(name); it != g.cluster_ids.end()) return it->second;
        int depth = 1;
        for (int p = scope(); p >= 0; p = g.clusters[static_cast<size_t>(p)].parent) ++depth;
        if (depth > kDiagramDeepest) deep = true;
        Cluster c;
        c.id = name;
        c.title = {name};
        c.parent = scope();
        c.state = true;
        g.clusters.push_back(std::move(c));
        return g.cluster_ids[name] = static_cast<int>(g.clusters.size()) - 1;
    };
    // A state named in the text (which may be a composite, or [*]).
    auto state = [&](std::string_view name, bool as_source) {
        name = diagram_trim(name);
        std::vector<std::string> classes;
        if (const size_t cls = name.find(":::"); cls != std::string_view::npos) {
            classes.emplace_back(diagram_trim(name.substr(cls + 3)));
            name = diagram_trim(name.substr(0, cls));
        }
        if (name == "[*]") {
            std::map<int, int>& which = as_source ? starts : ends;
            const auto it = which.find(scope());
            if (it != which.end()) return it->second;
            const int n = g.node((as_source ? "[*]start" : "[*]end") + std::to_string(scope()), scope());
            Node& nd = g.nodes[static_cast<size_t>(n)];
            nd.shape = as_source ? kShapeStart : kShapeEnd;
            nd.lines.clear();
            nd.given = true;
            return which[scope()] = n;
        }
        const std::string id(name);
        if (composites.count(id)) {
            const int c = composite(id);
            for (std::string& cl : classes) g.clusters[static_cast<size_t>(c)].classes.push_back(std::move(cl));
            return as_cluster(c);
        }
        const int n = g.node(id, scope());
        Node& nd = g.nodes[static_cast<size_t>(n)];
        if (!nd.given) nd.shape = kShapeState;
        for (std::string& cl : classes) nd.classes.push_back(std::move(cl));
        return n;
    };
    // A note: beside a state, in the scope that state is in.
    auto note = [&](std::string_view head, std::vector<std::string> text) {
        const std::string l = diagram_lower(head);
        const bool left = l.find(" left of ") != std::string::npos;
        const size_t of = l.find(" of ");
        if (of == std::string::npos) return;
        const int target = state(head.substr(of + 4), false);
        Node n;
        n.id = "note" + std::to_string(g.nodes.size());
        n.lines = std::move(text);
        n.shape = kShapeNote;
        n.given = true;
        n.note_of = target;
        n.note_left = left;
        n.cluster = is_cluster(target) ? g.clusters[static_cast<size_t>(cluster_of(target))].parent : g.nodes[static_cast<size_t>(target)].cluster;
        g.nodes.push_back(std::move(n));
    };
    bool in_note = false;
    std::string note_head;
    std::vector<std::string> note_text;
    auto too_deep = [&](size_t k) {
        *err = "line " + std::to_string(k) + ": states nested too deeply";
        return false;
    };
    for (size_t k = 1; k < st.size(); ++k) {
        if (deep) return too_deep(k);  // (the statement before this one)
        std::string_view s = st[k];
        const std::string l = diagram_lower(s);
        if (in_note) {
            if (l == "end note") {
                in_note = false;
                note(note_head, std::move(note_text));
                note_text.clear();
            } else {
                note_text.emplace_back(s);
            }
            continue;
        }
        if (l.starts_with("note ")) {
            const size_t colon = s.find(':');
            if (colon == std::string_view::npos) {
                in_note = true;
                note_head = std::string(s);
            } else {
                note(s.substr(0, colon), diagram_label(s.substr(colon + 1)));
            }
            continue;
        }
        if (l == "}") {
            if (!open.empty()) open.pop_back();
            continue;
        }
        if (l == "--" || l.starts_with("acctitle") || l.starts_with("accdescr") || l.starts_with("hide empty") || l.starts_with("scale ")) continue;
        if (l.starts_with("direction ")) {
            if (scope() >= 0) g.clusters[static_cast<size_t>(scope())].dir = direction(l.substr(10));
            else g.dir = direction(l.substr(10));
            continue;
        }
        if (l.starts_with("classdef ")) {
            std::string_view rest = diagram_trim(s.substr(9));
            const size_t sp = rest.find(' ');
            if (sp != std::string_view::npos) g.classes[std::string(rest.substr(0, sp))].over(parse_css(rest.substr(sp + 1)));
            continue;
        }
        if (l.starts_with("class ")) {
            std::string_view rest = diagram_trim(s.substr(6));
            const size_t sp = rest.rfind(' ');
            if (sp == std::string_view::npos) continue;
            std::vector<std::string> ids;
            const std::string_view list = rest.substr(0, sp);
            for (size_t at = 0; at <= list.size();) {
                const size_t c = std::min(list.find(',', at), list.size());
                if (c > at) ids.emplace_back(diagram_trim(list.substr(at, c - at)));
                at = c + 1;
            }
            g.class_of.push_back({ids, std::string(diagram_trim(rest.substr(sp + 1)))});
            continue;
        }
        if (l.starts_with("style ")) {
            std::string_view rest = diagram_trim(s.substr(6));
            const size_t sp = rest.find(' ');
            if (sp != std::string_view::npos) g.styles.push_back({std::string(rest.substr(0, sp)), parse_css(rest.substr(sp + 1))});
            continue;
        }
        if (l.starts_with("linkstyle ")) {
            link_style_line(g, s);
            continue;
        }
        if (l.starts_with("state ")) {
            std::string_view rest = diagram_trim(s.substr(6));
            const bool block = rest.ends_with('{');
            if (block) rest = diagram_trim(rest.substr(0, rest.size() - 1));
            std::vector<std::string> desc;
            if (rest.starts_with('"')) {
                const size_t q = rest.find('"', 1);
                if (q != std::string_view::npos) {
                    desc = diagram_label(rest.substr(0, q + 1));
                    rest = diagram_trim(rest.substr(q + 1));
                    if (diagram_lower(rest).starts_with("as ")) rest = diagram_trim(rest.substr(3));
                }
            }
            std::string_view name = rest;
            u8 shape = kShapeState;
            if (const size_t lt = rest.find("<<"); lt != std::string_view::npos) {
                const std::string kind = diagram_lower(rest.substr(lt));
                name = diagram_trim(rest.substr(0, lt));
                shape = kind.find("history") != std::string::npos ? kShapeCircle : kind.find("choice") != std::string::npos ? kShapeDiamond : (kind.find("fork") != std::string::npos || kind.find("join") != std::string::npos) ? kShapeBar : kShapeState;
            }
            if (const size_t colon = name.find(':'); colon != std::string_view::npos && !name.substr(colon).starts_with(":::")) {
                desc = diagram_label(name.substr(colon + 1));
                name = diagram_trim(name.substr(0, colon));
            }
            const int r = state(name, false);
            if (is_cluster(r)) {
                Cluster& c = g.clusters[static_cast<size_t>(cluster_of(r))];
                if (!desc.empty()) c.title = desc;
                if (block) open.push_back(cluster_of(r));
                continue;
            }
            Node& nd = g.nodes[static_cast<size_t>(r)];
            nd.shape = shape;
            if (!desc.empty()) nd.lines = desc;
            if (shape == kShapeDiamond || shape == kShapeBar) nd.lines.clear();
            nd.given = true;
            continue;
        }
        const size_t arrow = s.find("-->");
        if (arrow != std::string_view::npos) {
            std::string_view rest = s.substr(arrow + 3);
            Edge e;
            if (const size_t colon = rest.find(':'); colon != std::string_view::npos && !rest.substr(colon).starts_with(":::")) {
                e.label = diagram_label(rest.substr(colon + 1));
                rest = rest.substr(0, colon);
            }
            e.from = state(s.substr(0, arrow), true);
            e.to = state(rest, false);
            g.edges.push_back(std::move(e));
            if (g.nodes.size() > kMostNodes || g.edges.size() > kMostEdges) {
                *err = "too large to draw";
                return false;
            }
            continue;
        }
        if (const size_t colon = s.find(':'); colon != std::string_view::npos && !s.substr(colon).starts_with(":::")) {  // a state's description
            const int r = state(s.substr(0, colon), false);
            const std::vector<std::string> more = diagram_label(s.substr(colon + 1));
            if (is_cluster(r)) {
                g.clusters[static_cast<size_t>(cluster_of(r))].title = more;
                continue;
            }
            Node& nd = g.nodes[static_cast<size_t>(r)];
            if (!nd.given) nd.lines.clear();
            nd.lines.insert(nd.lines.end(), more.begin(), more.end());
            nd.given = true;
            continue;
        }
        const int r = state(s.ends_with('{') ? diagram_trim(s.substr(0, s.size() - 1)) : s, false);
        if (s.ends_with('{') && is_cluster(r)) open.push_back(cluster_of(r));
    }
    if (deep) return too_deep(st.size());
    link_styles(g);
    return true;
}

// A loop from a node to itself in a kind that draws its own boxes
// (diagram_layered's: a flowchart's loops are loop_of()'s), beside it (to
// the right of it when the ranks go down, under it when they go across;
// every other one left of it, or over it): where it leaves (s), runs
// straight out to (a), curves round through two control points to (b) and
// comes straight back in (t); the way out of the node; the middle of its
// label beyond it; how far out from the node it and its label reach.
struct LayeredLoop {
    DiagramVec s, a, c1, c2, b, t, out, label;
    bool back = false;  // (before the node across the ranks: left of it, or over it)
    float far = 0, along = 0;  // (along: how far it reaches across, from the side's middle)
};

// The loops of the nodes in subgraph c (all of them: c < -1), each node's
// in the order of their edges, on the two sides in turn: on each side the
// first close round the side's middle, each next one with its ends outside
// the ends (and the words beside them) before it, and its curve round the
// curves and labels before it (out further, and wider across if it must).
// Where the nodes are is taken as it is (their places, once laid out; only
// how far the loops reach, before).
std::map<int, std::vector<LayeredLoop>> layered_loops(const Graph& g, const DiagramFont& font, float size, float line, float u, int c) {
    std::map<int, std::vector<LayeredLoop>> out;
    // What the loops before take: points (out from the side, across from
    // its middle) on their curves and round their labels.
    std::map<std::pair<int, bool>, std::vector<DiagramVec>> taken;
    std::map<std::pair<int, bool>, float> wide;  // (how far across the last one's ends reach)
    // How far the ends (and words) of each side's loops reach out from the
    // first's ends: when the side is short for them, the first's go nearer
    // its middle.
    std::map<std::pair<int, bool>, float> beyond;
    {
        std::map<int, int> count;
        std::map<std::pair<int, bool>, const Edge*> last;
        for (const Edge& e : g.edges) {
            if (e.from != e.to || e.from < 0 || !e.laid) continue;
            const Node& n = g.nodes[static_cast<size_t>(e.from)];
            if (n.dead || (c >= -1 && n.cluster != c)) continue;
            const std::pair<int, bool> at{e.from, count[e.from]++ % 2 == 1};
            const float half = e.end_half >= 0 ? e.end_half : 5 * u;
            if (const auto it = last.find(at); it != last.end()) {
                const Edge& p = *it->second;
                beyond[at] += (p.end_half >= 0 ? p.end_half : 5 * u) + p.end_word + half + 4 * u;
            }
            last[at] = &e;
        }
        for (const auto& [at, e] : last) beyond[at] += (e->end_half >= 0 ? e->end_half : 5 * u) + e->end_word + 4 * u;
    }
    // A loop's curve: its ends ±h, straight out to `reach`, round through
    // control points `bulge` beyond that and ±w across.
    constexpr int kSteps = 24;
    auto curve = [](float h, float reach, float bulge, float w, float t) {
        const float r = 1 - t;
        return DiagramVec{reach + 3 * r * t * bulge, -h * r * r * r - 3 * w * r * r * t + 3 * w * r * t * t + h * t * t * t};
    };
    for (const Edge& e : g.edges) {
        if (e.from != e.to || e.from < 0 || !e.laid) continue;
        const Node& n = g.nodes[static_cast<size_t>(e.from)];
        if (n.dead || (c >= -1 && n.cluster != c)) continue;
        std::vector<LayeredLoop>& list = out[e.from];
        const bool back = list.size() % 2 == 1;
        std::vector<DiagramVec>& inner = taken[{e.from, back}];
        const bool vert = e.dir == 'D' || e.dir == 'U';
        const float sign = back ? -1.0f : 1.0f;
        const DiagramVec way = vert ? DiagramVec{sign, 0} : DiagramVec{0, sign}, side = vert ? DiagramVec{0, 1} : DiagramVec{1, 0};
        const float span = vert ? n.h : n.w, to_side = (vert ? n.w : n.h) / 2;
        const float half = e.end_half >= 0 ? e.end_half : 5 * u, gap = 5 * u, reach = e.end_reach;
        float lw = 0;
        for (const std::string& l : e.label) lw = std::max(lw, font.width(l, size));
        const float lh = static_cast<float>(e.label.size()) * line;
        // Its ends: outside the ends before (and their words), on the side.
        float h = std::max(std::min(span * 0.22f, span / 2 - beyond[{e.from, back}]), half + 2 * u);
        if (!inner.empty()) h = std::max(h, wide[{e.from, back}] + half + 4 * u);
        h = std::min(h, std::max(span * 0.46f, span * 0.22f));
        // Its curve: the closest that has all that is before inside it, a
        // gap from it.
        float bulge = 22 * u, w = 2 * h;
        if (!inner.empty()) {
            auto clear = [&](float b, float ww) {
                std::vector<DiagramVec> poly{{0, -h}};
                for (int i = 0; i <= kSteps; ++i) poly.push_back(curve(h, reach, b, ww, static_cast<float>(i) / kSteps));
                poly.push_back({0, h});
                for (const DiagramVec& q : inner) {
                    bool in = false;
                    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
                        const DiagramVec& p0 = poly[i];
                        const DiagramVec& p1 = poly[j];
                        if ((p0.y > q.y) != (p1.y > q.y) && q.x < (p1.x - p0.x) * (q.y - p0.y) / (p1.y - p0.y) + p0.x) in = !in;
                        if (i == 0) continue;  // (the side itself: no gap wanted from it)
                        const float dx = p1.x - p0.x, dy = p1.y - p0.y, l2 = dx * dx + dy * dy;
                        const float t = l2 > 0 ? std::clamp(((q.x - p0.x) * dx + (q.y - p0.y) * dy) / l2, 0.0f, 1.0f) : 0;
                        const float ox = q.x - p0.x - dx * t, oy = q.y - p0.y - dy * t;
                        if (ox * ox + oy * oy < gap * gap) return false;
                    }
                    if (!in) return false;
                }
                return true;
            };
            // (further out first, then wider; by multiplying, not pow(),
            // for the same numbers on every system)
            bool found = false;
            float b = 22 * u;
            for (int i = 0; i < 28 && !found; ++i, b *= 1.15f) {
                float ww = 2 * h;
                for (int j = 0; j < 10 && !found; ++j, ww *= 1.25f)
                    if (clear(b, ww)) bulge = b, w = ww, found = true;
            }
            if (!found) {  // (out beyond them all, at least)
                float far = 0;
                for (const DiagramVec& q : inner) far = std::max(far, q.x);
                bulge = std::max(bulge, (far + gap - reach) / 0.75f);
            }
        }
        LayeredLoop l;
        l.out = way, l.back = back;
        for (int i = 0; i <= kSteps; ++i) l.along = std::max(l.along, std::fabs(curve(h, reach, bulge, w, static_cast<float>(i) / kSteps).y));
        l.along = std::max(l.along, h + half + e.end_word);
        const DiagramVec m{n.x + way.x * to_side, n.y + way.y * to_side};
        auto at = [&](float o, float a) { return DiagramVec{m.x + way.x * o + side.x * a, m.y + way.y * o + side.y * a}; };
        l.s = at(0, -h), l.a = at(reach, -h), l.c1 = at(reach + bulge, -w), l.c2 = at(reach + bulge, w), l.b = at(reach, h), l.t = at(0, h);
        for (int i = 1; i < kSteps; ++i) inner.push_back(curve(h, reach, bulge, w, static_cast<float>(i) / kSteps));
        // Its label beyond it; how far it all reaches.
        if (lw > 0) {
            const float pw = lw + 12 * u, ph = lh + 6 * u;
            const float from = vert ? reach + bulge : reach + bulge + 6 * u, deep = vert ? pw : ph, across = (vert ? ph : pw) / 2;
            l.label = at(from + deep / 2, 0);
            l.far = from + deep;
            l.along = std::max(l.along, across);
            for (int i = 0; i <= 4; ++i) {
                const float f = static_cast<float>(i) / 4;
                inner.push_back({from + deep * f, -across}), inner.push_back({from + deep * f, across});
                inner.push_back({from, across * (2 * f - 1)}), inner.push_back({from + deep, across * (2 * f - 1)});
            }
        } else {
            l.label = m;
            l.far = reach + bulge;
        }
        wide[{e.from, back}] = h + half + e.end_word;
        list.push_back(l);
    }
    return out;
}

// ---------------------------------------------------------------- laying out

struct Adj {
    int other = 0;
    float w = 1;
    float off_self = 0, off_other = 0;  // where on each it joins, across (a port of a subgraph's)
};

struct LNode {
    enum Kind : u8 { kItem, kDummy, kLabel, kPortIn, kPortOut };
    u8 kind = kItem;
    int ref = -1;    // an item's node or subgraph
    int edge = -1;   // a dummy's, a label's or a port's edge
    float across = 0, along = 0;
    int rank = 0, order = 0;
    double pos = 0;  // across, its middle
    float hint = 0;  // a port's place in the level around (0 to 1)
    std::vector<Adj> up, down;
};

struct Port {
    int edge = 0;
    bool out = false;
    float hint = 0;
};

struct LevelSize {
    float w = 0, h = 0;
    std::map<int, float> port_off;  // across, from the box's middle, by edge
};

struct Layout {
    Graph& g;
    const DiagramStyle& style;
    const DiagramFont& font;
    float u, size, line;
    float nodesep, ranksep, edgesep, pad, title_h, px, py, wrap, wrap_most;
    std::vector<std::vector<Port>> ports;  // each subgraph's
    std::vector<int> depth;                // each subgraph's
    std::vector<int> ends_in, ends_out;    // each node's: how many edges end at it, and start
    long long points = 0;                  // laid out so far, in every level
    std::string gave_up;                   // why it stopped, if it did

    // Asked to stop (blit is quitting): the levels laid out give up.
    bool stopped() {
        if (gave_up.empty() && style.stop.stop_requested()) gave_up = "stopped";
        return !gave_up.empty();
    }

    // (compact: closer together across the ranks, and text wrapped
    // narrower, for a diagram too wide for its room)
    Layout(Graph& graph, const DiagramStyle& s, const DiagramFont& f, bool compact) : g(graph), style(s), font(f) {
        u = s.unit();
        size = s.size;
        line = f.line(size);
        nodesep = 40 * u * g.sep, ranksep = 46 * u * g.sep, edgesep = 16 * u;
        pad = 14 * u;
        title_h = line + 6 * u;
        px = 15 * u, py = 9 * u;
        wrap = std::max(f.width("abcdefghijklmnopqrstuvwxyz", size) * 1.0f, 160 * u);
        wrap_most = wrap;
        if (compact) nodesep *= 0.5f, edgesep *= 0.6f, wrap *= 0.55f;
        ports.assign(g.clusters.size(), {});
        ends_in.assign(g.nodes.size(), 0), ends_out.assign(g.nodes.size(), 0);
        for (const Edge& e : g.edges) {
            if (e.from == e.to || e.line == kInvisible) continue;
            if (e.from >= 0) ++ends_out[static_cast<size_t>(e.from)];
            if (e.to >= 0) ++ends_in[static_cast<size_t>(e.to)];
        }
        depth.assign(g.clusters.size(), 0);
        for (size_t c = 0; c < g.clusters.size(); ++c) {
            int d = 0;
            for (int p = g.clusters[c].parent; p >= 0 && d < 64; p = g.clusters[static_cast<size_t>(p)].parent) ++d;
            depth[c] = d;
        }
    }

    static bool vertical(char dir) { return dir == 'D' || dir == 'U'; }

    // Loops (edges from a node or subgraph to itself) leave its side across
    // the ranks, the first reaching so far out and each more a step further.
    static constexpr float kLoopReach = 32, kLoopStep = 16;
    float& loop_room(int ref) { return is_cluster(ref) ? g.clusters[static_cast<size_t>(cluster_of(ref))].loop_room : g.nodes[static_cast<size_t>(ref)].loop_room; }
    float loop_room_of(int ref) const {
        if (ref >= 0) return g.nodes[static_cast<size_t>(ref)].loop_room;
        return is_cluster(ref) ? g.clusters[static_cast<size_t>(cluster_of(ref))].loop_room : 0;
    }

    // What, at level c, a reference is in: an item of that level (a node, or
    // a subgraph holding it); -1 if it is not in c at all, or is c.
    int item_of(int ref, int c) const {
        int r = ref;
        for (int guard = 0; guard < 128; ++guard) {
            const int parent = is_cluster(r) ? g.clusters[static_cast<size_t>(cluster_of(r))].parent : g.nodes[static_cast<size_t>(r)].cluster;
            if (parent == c) return r;
            if (parent == -1) return kNowhere;
            r = as_cluster(parent);
        }
        return kNowhere;
    }
    // Where the text first names a node, or anything in a subgraph.
    size_t first_named(int ref) const {
        if (!is_cluster(ref)) return static_cast<size_t>(ref);
        size_t best = g.nodes.size() + static_cast<size_t>(cluster_of(ref));
        for (size_t n = 0; n < g.nodes.size() && n < best; ++n)
            if (!g.nodes[n].dead && inside(static_cast<int>(n), cluster_of(ref))) best = n;
        return best;
    }
    bool inside(int ref, int c) const { return item_of(ref, c) != kNowhere && !(is_cluster(ref) && cluster_of(ref) == c); }

    // A table's columns (its cells' widest; a line with no tab is in none)
    // and its size: a band for its name, a gap at each rule.
    struct TableSize {
        std::vector<float> cols;
        float w = 0, h = 0;
    };
    static constexpr float kTableGap = 14, kTableRule = 9;
    TableSize table_size(const Node& n) const {
        TableSize t;
        bool name = true;
        float whole = 0;
        for (const std::string& l : n.lines) {
            if (l == "---") {
                name = false, t.h += kTableRule * u;
                continue;
            }
            t.h += line;
            if (name || l.find('\t') == std::string::npos) {
                whole = std::max(whole, font.width(l, size, name));
                continue;
            }
            size_t k = 0;
            for (size_t at = 0; at <= l.size(); ++k) {
                const size_t tab = std::min(l.find('\t', at), l.size());
                if (t.cols.size() <= k) t.cols.push_back(0);
                t.cols[k] = std::max(t.cols[k], font.width(std::string_view(l).substr(at, tab - at), size));
                at = tab + 1;
            }
        }
        float across = 0;
        for (const float c : t.cols) across += c + (across > 0 ? kTableGap * u : 0);
        t.w = std::max(whole, across) + 1.6f * px, t.h += 1.2f * py;
        return t;
    }

    // The size of a node's shape round its text.
    void measure(Node& n, char dir) {
        if (n.fixed) return;
        const float tiny = 14 * u;
        switch (n.shape) {
            case kShapeStart: n.w = n.h = tiny; return;
            case kShapeEnd: n.w = n.h = tiny * 1.2f; return;
            case kShapeBar:
                n.w = vertical(dir) ? 72 * u : 8 * u;
                n.h = vertical(dir) ? 8 * u : 72 * u;
                return;
            case kShapeDiamond:
                if (n.lines.empty()) {
                    n.w = n.h = 26 * u;
                    return;
                }
                break;
            default: break;
        }
        if (n.shape == kShapeTable) {
            const TableSize t = table_size(n);
            n.w = std::max(t.w, 2 * line), n.h = t.h;
            return;
        }
        // (a word no longer than the widest a line may be is not broken)
        float widest = n.shape == kShapeDiamond ? wrap * 0.9f : wrap;
        for (const std::string& l : n.lines)
            for (size_t at = 0; at < l.size();) {
                const size_t sp = std::min(l.find(' ', at), l.size());
                const float word = font.width(std::string_view(l).substr(at, sp - at), size, n.style.bold);
                if (word <= wrap_most) widest = std::max(widest, word);
                at = sp + 1;
            }
        n.lines = diagram_wrap(n.lines, widest, size, font);
        float tw = 0;
        for (const std::string& l : n.lines) tw = std::max(tw, font.width(l, size, n.style.bold));
        const float th = static_cast<float>(std::max<size_t>(1, n.lines.size())) * line;
        const bool note = n.shape == kShapeNote;
        const DiagramVec s = diagram_shape_size(n.shape, tw, th, note ? 10 * u : px, note ? 7 * u : py);
        // (at least twice as wide as a line is tall: blank lines are not a needle)
        n.w = std::max({s.x, g.state ? 40 * u : 30 * u, 2 * line}), n.h = s.y;
        // Wide enough across for the edges at a side of it to be told apart
        // (five arrowheads on a small state's side were a heap).
        const size_t self = static_cast<size_t>(&n - g.nodes.data());
        const int in = ends_in[self], out = ends_out[self], most = std::max({in, out, 3 * (in + out) / 4});  // (back edges come in on the side others leave)
        if (most >= 3 && n.shape != kShapeNote) (vertical(dir) ? n.w : n.h) = std::max(vertical(dir) ? n.w : n.h, 20 * u * static_cast<float>(most));
    }

    // ------------------------------------------------ one level

    LevelSize level(int c, char dir, int lvl_depth) {
        const bool vert = vertical(dir);
        std::vector<LNode> ln;
        std::map<int, int> item;  // reference -> its LNode
        for (size_t n = 0; n < g.nodes.size(); ++n)
            if (!g.nodes[n].dead && g.nodes[n].cluster == c) {
                measure(g.nodes[n], dir);
                LNode x;
                x.ref = static_cast<int>(n);
                item[x.ref] = static_cast<int>(ln.size());
                ln.push_back(x);
            }
        for (size_t k = 0; k < g.clusters.size(); ++k)
            if (g.clusters[k].parent == c) {
                LNode x;
                x.ref = as_cluster(static_cast<int>(k));
                item[x.ref] = static_cast<int>(ln.size());
                ln.push_back(x);
            }
        const size_t items = ln.size();
        // This level's edges (between two of its items), and its ports' (each
        // from or to one).
        struct LEdge {
            int u, v;  // LNodes, in the order of the ranks once cycles are broken
            int edge;
            int len;
            bool port = false;
        };
        std::vector<LEdge> le;
        for (size_t e = 0; e < g.edges.size(); ++e) {
            Edge& ed = g.edges[e];
            if (ed.from == ed.to) continue;
            const int a = item_of(ed.from, c), b = item_of(ed.to, c);
            const auto ia = item.find(a), ib = item.find(b);
            if (ia == item.end() || ib == item.end() || a == b) continue;
            le.push_back({ia->second, ib->second, static_cast<int>(e), ed.minlen * 2});
        }
        // Edges between this subgraph itself and what is in it: through a
        // port of its own, on its border (out of it on the side edges come
        // in, into it on the side they go out).
        if (c >= 0)
            for (size_t e = 0; e < g.edges.size(); ++e) {
                Edge& ed = g.edges[e];
                const int self = as_cluster(c);
                const bool out_of = ed.from == self && ed.to != self && inside(ed.to, c), into = ed.to == self && ed.from != self && inside(ed.from, c);
                if (!out_of && !into) continue;
                ed.a = ed.from, ed.b = ed.to;
                ed.dir = dir, ed.laid = true, ed.own = true;
                ports[static_cast<size_t>(c)].push_back({static_cast<int>(e), into, 0.5f});
            }
        std::vector<int> port_ln;
        if (c >= 0)
            for (const Port& p : ports[static_cast<size_t>(c)]) {
                const Edge& ed = g.edges[static_cast<size_t>(p.edge)];
                // (the end inside: the far end of an edge going out, the near one of one coming in)
                const int end_ref = p.out ? ed.a : ed.b;
                const auto it = item.find(item_of(end_ref, c));
                if (it == item.end()) continue;
                LNode x;
                x.kind = p.out ? LNode::kPortOut : LNode::kPortIn;
                x.edge = p.edge;
                x.hint = p.hint;
                port_ln.push_back(static_cast<int>(ln.size()));
                ln.push_back(x);
                if (p.out) le.push_back({it->second, static_cast<int>(ln.size()) - 1, p.edge, 2, true});
                else le.push_back({static_cast<int>(ln.size()) - 1, it->second, p.edge, 2, true});
            }

        // Cycles broken: a depth-first walk, from the ports in, the sources,
        // then the rest, each in the order the text first names them (as
        // Mermaid's does); an edge back to a node on the way is turned round.
        {
            std::vector<std::vector<int>> out(ln.size());
            std::vector<int> indeg(ln.size(), 0);
            for (size_t k = 0; k < le.size(); ++k) out[static_cast<size_t>(le[k].u)].push_back(static_cast<int>(k)), ++indeg[static_cast<size_t>(le[k].v)];
            std::vector<u8> state(ln.size(), 0);
            std::vector<std::pair<int, size_t>> stack;
            auto walk = [&](int from) {
                if (state[static_cast<size_t>(from)]) return;
                state[static_cast<size_t>(from)] = 1;
                stack.push_back({from, 0});
                while (!stack.empty()) {
                    auto& [v, next] = stack.back();
                    if (next < out[static_cast<size_t>(v)].size()) {
                        LEdge& e = le[static_cast<size_t>(out[static_cast<size_t>(v)][next++])];
                        if (e.u != v) continue;
                        if (state[static_cast<size_t>(e.v)] == 1) {
                            std::swap(e.u, e.v);
                            if (!e.port) g.edges[static_cast<size_t>(e.edge)].reversed = !g.edges[static_cast<size_t>(e.edge)].reversed;
                        } else if (state[static_cast<size_t>(e.v)] == 0) {
                            state[static_cast<size_t>(e.v)] = 1;
                            stack.push_back({e.v, 0});
                        }
                    } else {
                        state[static_cast<size_t>(v)] = 2;
                        stack.pop_back();
                    }
                }
            };
            std::vector<int> by_text(items);
            std::vector<size_t> named(items);
            for (size_t v = 0; v < items; ++v) by_text[v] = static_cast<int>(v), named[v] = first_named(ln[v].ref);
            std::stable_sort(by_text.begin(), by_text.end(), [&](int a, int b) { return named[static_cast<size_t>(a)] < named[static_cast<size_t>(b)]; });
            for (const int p : port_ln)
                if (ln[static_cast<size_t>(p)].kind == LNode::kPortIn) walk(p);
            for (const int v : by_text)
                if (indeg[static_cast<size_t>(v)] == 0) walk(v);
            for (const int v : by_text) walk(v);
            for (size_t v = 0; v < ln.size(); ++v) walk(static_cast<int>(v));
        }
        for (const LEdge& e : le)
            if (!e.port) {
                Edge& ed = g.edges[static_cast<size_t>(e.edge)];
                ed.a = ed.reversed ? ed.to : ed.from;
                ed.b = ed.reversed ? ed.from : ed.to;
                ed.dir = dir;
                ed.laid = true;
            }

        // Ranks: as early as each can be, then each moved to where its edges
        // are shortest (the median of where they would have it).
        {
            const size_t n = ln.size();
            std::vector<std::vector<int>> out(n), in(n);
            for (size_t k = 0; k < le.size(); ++k) out[static_cast<size_t>(le[k].u)].push_back(static_cast<int>(k)), in[static_cast<size_t>(le[k].v)].push_back(static_cast<int>(k));
            std::vector<int> indeg(n), queue;
            for (size_t v = 0; v < n; ++v) {
                indeg[v] = static_cast<int>(in[v].size());
                if (!indeg[v]) queue.push_back(static_cast<int>(v));
            }
            std::vector<int> topo;
            for (size_t q = 0; q < queue.size(); ++q) {
                const int v = queue[q];
                topo.push_back(v);
                for (const int k : out[static_cast<size_t>(v)]) {
                    LEdge& e = le[static_cast<size_t>(k)];
                    ln[static_cast<size_t>(e.v)].rank = std::max(ln[static_cast<size_t>(e.v)].rank, ln[static_cast<size_t>(v)].rank + e.len);
                    if (--indeg[static_cast<size_t>(e.v)] == 0) queue.push_back(e.v);
                }
            }
            const int passes = n > 400 ? 2 : 8;
            for (int pass = 0; pass < passes; ++pass) {
                if (stopped()) return {};
                bool moved = false;
                for (int t = static_cast<int>(topo.size()) - 1; t >= 0; --t) {
                    const int v = topo[static_cast<size_t>(t)];
                    if (ln[static_cast<size_t>(v)].kind != LNode::kItem) continue;
                    std::vector<int> want;
                    int lo = -1 << 28, hi = 1 << 28;
                    for (const int k : in[static_cast<size_t>(v)]) {
                        const LEdge& e = le[static_cast<size_t>(k)];
                        want.push_back(ln[static_cast<size_t>(e.u)].rank + e.len);
                        lo = std::max(lo, want.back());
                    }
                    for (const int k : out[static_cast<size_t>(v)]) {
                        const LEdge& e = le[static_cast<size_t>(k)];
                        want.push_back(ln[static_cast<size_t>(e.v)].rank - e.len);
                        hi = std::min(hi, want.back());
                    }
                    if (want.empty() || lo > hi) continue;
                    std::sort(want.begin(), want.end());
                    int r = want[(want.size() - 1) / 2];
                    r = std::clamp(r, lo, hi);
                    if ((r - ln[static_cast<size_t>(v)].rank) % 2) continue;  // (kept on the ranks of nodes, not between them)
                    if (r != ln[static_cast<size_t>(v)].rank) ln[static_cast<size_t>(v)].rank = r, moved = true;
                }
                if (!moved) break;
            }
            // Notes: in the rank of what they are beside.
            for (size_t v = 0; v < items; ++v)
                if (const int ref = ln[v].ref; ref >= 0 && g.nodes[static_cast<size_t>(ref)].note_of != -1)
                    if (const auto it = item.find(g.nodes[static_cast<size_t>(ref)].note_of); it != item.end()) ln[v].rank = ln[static_cast<size_t>(it->second)].rank;
            // Ports at the edge of the box: before the first rank, after the last.
            int lo = 1 << 28, hi = -(1 << 28);
            for (size_t v = 0; v < items; ++v) lo = std::min(lo, ln[v].rank), hi = std::max(hi, ln[v].rank);
            if (items == 0) lo = hi = 0;
            // (A rank further out on a side where an edge of the subgraph's own
            // has a label: the label's point, between.)
            int in_gap = 1, out_gap = 1;
            for (const int p : port_ln) {
                const Edge& ed = g.edges[static_cast<size_t>(ln[static_cast<size_t>(p)].edge)];
                if (ed.own && !ed.label.empty() && ed.line != kInvisible) (ln[static_cast<size_t>(p)].kind == LNode::kPortIn ? in_gap : out_gap) = 2;
            }
            for (const int p : port_ln) ln[static_cast<size_t>(p)].rank = ln[static_cast<size_t>(p)].kind == LNode::kPortIn ? lo - in_gap : hi + out_gap;
            int least = 1 << 28;
            for (const LNode& x : ln) least = std::min(least, x.rank);
            for (LNode& x : ln) x.rank -= least;
        }

        // The subgraphs' ports: where an edge between items here goes into one.
        for (const LEdge& e : le) {
            const Edge& ed = g.edges[static_cast<size_t>(e.edge)];
            const LNode& lu = ln[static_cast<size_t>(e.u)];
            const LNode& lv = ln[static_cast<size_t>(e.v)];
            if (lu.kind == LNode::kItem && is_cluster(lu.ref) && inside(ed.a, cluster_of(lu.ref)))
                ports[static_cast<size_t>(cluster_of(lu.ref))].push_back({e.edge, true, 0});
            if (lv.kind == LNode::kItem && is_cluster(lv.ref) && inside(ed.b, cluster_of(lv.ref)))
                ports[static_cast<size_t>(cluster_of(lv.ref))].push_back({e.edge, false, 0});
        }

        // Chains: an edge across more than one rank goes through a point at
        // each between (its label one of them, in the middle).
        {
            long long between = 0;
            for (const LEdge& e : le) between += std::max(0, ln[static_cast<size_t>(e.v)].rank - ln[static_cast<size_t>(e.u)].rank - 1);
            points += static_cast<long long>(ln.size()) + between;
            if (points > kMostPoints) {
                gave_up = "too large to draw";
                return {};
            }
        }
        std::vector<std::vector<int>> chain(le.size());
        for (size_t k = 0; k < le.size(); ++k) {
            const LEdge& e = le[k];
            Edge& ed = g.edges[static_cast<size_t>(e.edge)];
            const int r0 = ln[static_cast<size_t>(e.u)].rank, r1 = ln[static_cast<size_t>(e.v)].rank;
            const int mid = r0 + (r1 - r0) / 2;
            chain[k].push_back(e.u);
            for (int r = r0 + 1; r < r1; ++r) {
                LNode d;
                d.kind = LNode::kDummy;
                d.edge = e.edge;
                d.rank = r;
                if ((!e.port || ed.own) && r == mid && !ed.label.empty() && ed.line != kInvisible) {
                    d.kind = LNode::kLabel;
                    ed.label = diagram_wrap(ed.label, wrap, size, font);
                    float tw = 0;
                    for (const std::string& l : ed.label) tw = std::max(tw, font.width(l, size));
                    ed.label_w = tw + 12 * u;
                    ed.label_h = static_cast<float>(ed.label.size()) * line + 6 * u;
                    d.across = vert ? ed.label_w : ed.label_h;
                    d.along = vert ? ed.label_h : ed.label_w;
                }
                chain[k].push_back(static_cast<int>(ln.size()));
                ln.push_back(d);
            }
            chain[k].push_back(e.v);
            for (size_t i = 0; i + 1 < chain[k].size(); ++i) {
                const int a = chain[k][i], b = chain[k][i + 1];
                const bool da = ln[static_cast<size_t>(a)].kind != LNode::kItem, db = ln[static_cast<size_t>(b)].kind != LNode::kItem;
                const float w = da && db ? 8.0f : da || db ? 2.0f : 1.0f;
                ln[static_cast<size_t>(a)].down.push_back({b, w});
                ln[static_cast<size_t>(b)].up.push_back({a, w});
            }
        }

        // Order within the ranks.
        int ranks = 0;
        for (const LNode& x : ln) ranks = std::max(ranks, x.rank + 1);
        std::vector<std::vector<int>> layer(static_cast<size_t>(ranks));
        {
            // First: the order a walk down from the top meets them in.
            std::vector<u8> seen(ln.size(), 0);
            std::vector<int> by_rank(ln.size());
            for (size_t v = 0; v < ln.size(); ++v) by_rank[v] = static_cast<int>(v);
            std::stable_sort(by_rank.begin(), by_rank.end(), [&](int a, int b) { return ln[static_cast<size_t>(a)].rank < ln[static_cast<size_t>(b)].rank; });
            std::vector<int> stack;
            for (const int start : by_rank) {
                if (seen[static_cast<size_t>(start)]) continue;
                stack.push_back(start);
                while (!stack.empty()) {
                    const int v = stack.back();
                    stack.pop_back();
                    if (seen[static_cast<size_t>(v)]) continue;
                    seen[static_cast<size_t>(v)] = 1;
                    layer[static_cast<size_t>(ln[static_cast<size_t>(v)].rank)].push_back(v);
                    const auto& d = ln[static_cast<size_t>(v)].down;
                    for (auto it = d.rbegin(); it != d.rend(); ++it)
                        if (!seen[static_cast<size_t>(it->other)]) stack.push_back(it->other);
                }
            }
            for (std::vector<int>& l : layer) {
                if (l.empty() || (ln[static_cast<size_t>(l[0])].kind != LNode::kPortIn && ln[static_cast<size_t>(l[0])].kind != LNode::kPortOut)) continue;
                std::stable_sort(l.begin(), l.end(), [&](int a, int b) { return ln[static_cast<size_t>(a)].hint < ln[static_cast<size_t>(b)].hint; });
            }
        }
        auto renumber = [&] {
            for (std::vector<int>& l : layer)
                for (size_t i = 0; i < l.size(); ++i) ln[static_cast<size_t>(l[i])].order = static_cast<int>(i);
        };
        auto notes_beside = [&](std::vector<int>& l) {
            for (size_t i = 0; i < l.size(); ++i) {
                const LNode& x = ln[static_cast<size_t>(l[i])];
                if (x.kind != LNode::kItem || x.ref < 0) continue;
                const Node& nd = g.nodes[static_cast<size_t>(x.ref)];
                if (nd.note_of == -1) continue;
                const auto t = item.find(nd.note_of);
                if (t == item.end()) continue;
                const int note = l[i];
                l.erase(l.begin() + static_cast<std::ptrdiff_t>(i));
                const auto at = std::find(l.begin(), l.end(), t->second);
                if (at == l.end()) {
                    l.insert(l.begin() + static_cast<std::ptrdiff_t>(i), note);
                    continue;
                }
                l.insert(nd.note_left ? at : at + 1, note);
            }
        };
        for (std::vector<int>& l : layer) notes_beside(l);
        renumber();
        auto crossings = [&] {
            long long total = 0;
            std::vector<std::pair<int, int>> pairs;
            std::vector<int> tree;
            for (size_t r = 0; r + 1 < layer.size(); ++r) {
                pairs.clear();
                for (const int v : layer[r])
                    for (const Adj& a : ln[static_cast<size_t>(v)].down) pairs.push_back({ln[static_cast<size_t>(v)].order, ln[static_cast<size_t>(a.other)].order});
                std::sort(pairs.begin(), pairs.end());
                const size_t m = layer[r + 1].size() + 1;
                tree.assign(m + 1, 0);
                for (size_t k = 0; k < pairs.size(); ++k) {
                    // (how many before it went further right)
                    int above = 0;
                    for (int i = static_cast<int>(m); i > 0; i -= i & -i) above += tree[static_cast<size_t>(i)];
                    for (int i = pairs[k].second + 1; i > 0; i -= i & -i) above -= tree[static_cast<size_t>(i)];
                    total += above;
                    for (int i = pairs[k].second + 1; i <= static_cast<int>(m); i += i & -i) ++tree[static_cast<size_t>(i)];
                }
            }
            return total;
        };
        auto fixed = [&](const std::vector<int>& l) {
            return !l.empty() && (ln[static_cast<size_t>(l[0])].kind == LNode::kPortIn || ln[static_cast<size_t>(l[0])].kind == LNode::kPortOut);
        };
        auto sweep = [&](bool down, bool right) {
            const int n = static_cast<int>(layer.size());
            for (int k = 1; k < n; ++k) {
                const int r = down ? k : n - 1 - k;
                std::vector<int>& l = layer[static_cast<size_t>(r)];
                if (fixed(l)) continue;
                std::vector<std::pair<double, int>> movable;
                std::vector<u8> moves(l.size(), 0);
                for (size_t i = 0; i < l.size(); ++i) {
                    const LNode& x = ln[static_cast<size_t>(l[i])];
                    const std::vector<Adj>& adj = down ? x.up : x.down;
                    double sum = 0, w = 0;
                    for (const Adj& a : adj) sum += a.w * ln[static_cast<size_t>(a.other)].order, w += a.w;
                    if (w > 0) movable.push_back({sum / w, l[i]}), moves[i] = 1;
                }
                // (equal ones kept in their order, or every other time turned
                // round: a tie broken the other way may cross less)
                if (right) std::reverse(movable.begin(), movable.end());
                std::stable_sort(movable.begin(), movable.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                size_t next = 0;
                for (size_t i = 0; i < l.size(); ++i)
                    if (moves[i]) l[i] = movable[next++].second;
                notes_beside(l);
                for (size_t i = 0; i < l.size(); ++i) ln[static_cast<size_t>(l[i])].order = static_cast<int>(i);
            }
        };
        {
            const size_t work = ln.size() + le.size();
            const int iterations = work > 3000 ? 2 : work > 800 ? 6 : 24;
            long long best = crossings();
            std::vector<std::vector<int>> best_layer = layer;
            for (int it = 0; it < iterations && best > 0; ++it) {
                if (stopped()) return {};
                sweep(it % 2 == 0, it % 4 >= 2);
                const long long c2 = crossings();
                if (c2 < best) best = c2, best_layer = layer;
            }
            layer = best_layer;
            renumber();
            // Neighbours swapped where that crosses less.
            if (work <= 800 && best > 0) {
                for (int pass = 0; pass < 8; ++pass) {
                    bool better = false;
                    for (size_t r = 0; r < layer.size(); ++r) {
                        std::vector<int>& l = layer[r];
                        if (fixed(l)) continue;
                        for (size_t i = 0; i + 1 < l.size(); ++i) {
                            auto cross_pair = [&](int a, int b) {
                                long long n = 0;
                                for (const bool d : {false, true}) {
                                    const auto& aa = d ? ln[static_cast<size_t>(a)].down : ln[static_cast<size_t>(a)].up;
                                    const auto& bb = d ? ln[static_cast<size_t>(b)].down : ln[static_cast<size_t>(b)].up;
                                    for (const Adj& x : aa)
                                        for (const Adj& y : bb) n += ln[static_cast<size_t>(x.other)].order > ln[static_cast<size_t>(y.other)].order;
                                }
                                return n;
                            };
                            const int a = l[i], b = l[i + 1];
                            const bool note = (ln[static_cast<size_t>(a)].ref >= 0 && g.nodes[static_cast<size_t>(ln[static_cast<size_t>(a)].ref)].note_of != -1) ||
                                              (ln[static_cast<size_t>(b)].ref >= 0 && g.nodes[static_cast<size_t>(ln[static_cast<size_t>(b)].ref)].note_of != -1);
                            if (!note && cross_pair(b, a) < cross_pair(a, b)) {
                                std::swap(l[i], l[i + 1]);
                                ln[static_cast<size_t>(l[i])].order = static_cast<int>(i);
                                ln[static_cast<size_t>(l[i + 1])].order = static_cast<int>(i + 1);
                                better = true;
                            }
                        }
                    }
                    if (!better) break;
                }
            }
        }

        // The subgraphs here, laid out (each knowing where its ports' edges
        // come from around it), and so their sizes.
        std::map<int, LevelSize> inner;
        for (size_t v = 0; v < items; ++v) {
            if (!is_cluster(ln[v].ref)) continue;
            const int k = cluster_of(ln[v].ref);
            for (Port& p : ports[static_cast<size_t>(k)])
                for (size_t q = 0; q < le.size(); ++q) {
                    if (le[q].edge != p.edge) continue;
                    const std::vector<int>& ch = chain[q];
                    const int next = p.out ? ch[1] : ch[ch.size() - 2];
                    const size_t width = layer[static_cast<size_t>(ln[static_cast<size_t>(next)].rank)].size();
                    p.hint = (ln[static_cast<size_t>(next)].order + 0.5f) / static_cast<float>(std::max<size_t>(1, width));
                }
            const Cluster& cl = g.clusters[static_cast<size_t>(k)];
            const char inner_dir = ports[static_cast<size_t>(k)].empty() && cl.dir ? cl.dir : dir;
            inner[k] = level(k, inner_dir, lvl_depth + 1);
            if (!gave_up.empty()) return {};
        }
        // Sizes, across and along.
        for (size_t v = 0; v < items; ++v) {
            LNode& x = ln[v];
            float w, h;
            if (is_cluster(x.ref)) w = inner[cluster_of(x.ref)].w, h = inner[cluster_of(x.ref)].h;
            else w = g.nodes[static_cast<size_t>(x.ref)].w, h = g.nodes[static_cast<size_t>(x.ref)].h;
            x.across = vert ? w : h;
            x.along = vert ? h : w;
        }
        // An edge into a subgraph's port joins it where that port is.
        for (size_t q = 0; q < le.size(); ++q) {
            const std::vector<int>& ch = chain[q];
            for (const bool front : {true, false}) {
                const int end = front ? ch.front() : ch.back();
                const LNode& x = ln[static_cast<size_t>(end)];
                if (x.kind != LNode::kItem || !is_cluster(x.ref)) continue;
                const LevelSize& ls = inner[cluster_of(x.ref)];
                const auto it = ls.port_off.find(le[q].edge);
                if (it == ls.port_off.end()) continue;
                const int nb = front ? ch[1] : ch[ch.size() - 2];
                for (Adj& a : front ? ln[static_cast<size_t>(end)].down : ln[static_cast<size_t>(end)].up)
                    if (a.other == nb) a.off_self = it->second;
                for (Adj& a : front ? ln[static_cast<size_t>(nb)].up : ln[static_cast<size_t>(nb)].down)
                    if (a.other == end) a.off_other = it->second;
            }
        }
        // Loops: room beside their node or subgraph, for them and their
        // labels (beyond the outermost, one under another). A kind that
        // draws its own boxes has all of a node's on its two sides in turn,
        // each round the ones before and their labels (layered_loops()).
        if (g.layered) {
            for (Edge& ed : g.edges)
                if (ed.from == ed.to && ed.from >= 0 && g.nodes[static_cast<size_t>(ed.from)].cluster == c && !g.nodes[static_cast<size_t>(ed.from)].dead) {
                    ed.label = diagram_wrap(ed.label, wrap, size, font);
                    ed.dir = dir;
                    ed.laid = true;
                }
            for (const auto& [node, loops] : layered_loops(g, font, size, line, u, c))
                for (const LayeredLoop& lp : loops) {
                    Node& n = g.nodes[static_cast<size_t>(node)];
                    float& room = lp.back ? n.loop_back : n.loop_room;
                    room = std::max(room, lp.far);
                    n.loop_along = std::max(n.loop_along, lp.along);
                }
        } else {
            struct Room {
                int loops = 0;
                float labels = 0;  // across: the widest (down) or all of them, one under another (across)
            };
            std::map<int, Room> rooms;
            for (Edge& ed : g.edges) {
                if (ed.from != ed.to) continue;
                const int ref = ed.from;
                const bool here = is_cluster(ref) ? g.clusters[static_cast<size_t>(cluster_of(ref))].parent == c
                                                  : !g.nodes[static_cast<size_t>(ref)].dead && g.nodes[static_cast<size_t>(ref)].cluster == c;
                if (!here) continue;
                Room& r = rooms[ref];
                ed.loop = r.loops++;
                ed.dir = dir;
                ed.laid = true;
                if (ed.label.empty() || ed.line == kInvisible) continue;
                ed.label = diagram_wrap(ed.label, wrap, size, font);
                float lw = 0;
                for (const std::string& l : ed.label) lw = std::max(lw, font.width(l, size));
                ed.label_w = lw + 12 * u, ed.label_h = static_cast<float>(ed.label.size()) * line + 6 * u;
                r.labels = vert ? std::max(r.labels, ed.label_w) : r.labels + ed.label_h + 2 * u;
            }
            for (const auto& [ref, r] : rooms)
                loop_room(ref) = (kLoopReach + kLoopStep * static_cast<float>(r.loops - 1)) * u + (r.labels > 0 ? 6 * u + r.labels : 0) + 2 * u;
        }

        // Across: each node where the mean of its neighbours would have it,
        // nodes in a rank kept apart; over and over, down and up.
        auto gap = [&](const LNode& a, const LNode& b) {
            const bool ia = a.kind == LNode::kItem || a.kind == LNode::kLabel, ib = b.kind == LNode::kItem || b.kind == LNode::kLabel;
            float gp = ia && ib ? nodesep : ia || ib ? (nodesep + edgesep) / 2 : edgesep;
            const bool note = (a.kind == LNode::kItem && a.ref >= 0 && g.nodes[static_cast<size_t>(a.ref)].note_of != -1) ||
                              (b.kind == LNode::kItem && b.ref >= 0 && g.nodes[static_cast<size_t>(b.ref)].note_of != -1);
            if (note) gp = nodesep * 0.6f;
            if (a.kind == LNode::kItem) gp += loop_room_of(a.ref);
            if (b.kind == LNode::kItem && b.ref >= 0) gp += g.nodes[static_cast<size_t>(b.ref)].loop_back;
            return gp + (a.across + b.across) / 2;
        };
        for (std::vector<int>& l : layer) {
            double at = 0;
            for (size_t i = 0; i < l.size(); ++i) {
                if (i) at += gap(ln[static_cast<size_t>(l[i - 1])], ln[static_cast<size_t>(l[i])]);
                ln[static_cast<size_t>(l[i])].pos = at;
            }
        }
        {
            const size_t work = ln.size();
            const int passes = work > 2000 ? 6 : work > 500 ? 20 : 60;
            std::vector<double> want, weight, sep, x;
            for (int pass = 0; pass < passes; ++pass) {
                if (stopped()) return {};
                const bool down = pass % 2 == 0;
                for (size_t k = 0; k < layer.size(); ++k) {
                    std::vector<int>& l = layer[down ? k : layer.size() - 1 - k];
                    const size_t n = l.size();
                    if (!n) continue;
                    want.assign(n, 0), weight.assign(n, 0), sep.assign(n, 0), x.assign(n, 0);
                    for (size_t i = 0; i < n; ++i) {
                        const LNode& v = ln[static_cast<size_t>(l[i])];
                        double sum = 0, w = 0;
                        for (const std::vector<Adj>* adj : {&v.up, &v.down})
                            for (const Adj& a : *adj) {
                                sum += a.w * (ln[static_cast<size_t>(a.other)].pos + a.off_other - a.off_self);
                                w += a.w;
                            }
                        want[i] = w > 0 ? sum / w : v.pos;
                        weight[i] = w > 0 ? w : 0.05;
                        if (i) sep[i] = gap(ln[static_cast<size_t>(l[i - 1])], v);
                    }
                    // (pool adjacent violators: the nearest to what is wanted that keeps them apart)
                    struct Block {
                        double w, wt;
                        size_t from, n;
                    };
                    std::vector<Block> blocks;
                    double off = 0;
                    std::vector<double> offs(n);
                    for (size_t i = 0; i < n; ++i) {
                        off += sep[i];
                        offs[i] = off;
                        blocks.push_back({weight[i], weight[i] * (want[i] - off), i, 1});
                        while (blocks.size() >= 2) {
                            Block& b = blocks.back();
                            Block& a = blocks[blocks.size() - 2];
                            if (a.wt / a.w < b.wt / b.w) break;
                            a.w += b.w, a.wt += b.wt, a.n += b.n;
                            blocks.pop_back();
                        }
                    }
                    for (const Block& b : blocks)
                        for (size_t i = b.from; i < b.from + b.n; ++i) ln[static_cast<size_t>(l[i])].pos = b.wt / b.w + offs[i];
                }
            }
        }

        // Along: each rank as deep as its deepest, half the rank gap between
        // one and the next (a node's rank and the rank of the points between).
        std::vector<float> depth_of(layer.size(), 0), at(layer.size(), 0);
        const bool has_in = !layer.empty() && fixed(layer.front()) && ln[static_cast<size_t>(layer.front()[0])].kind == LNode::kPortIn;
        const bool has_out = !layer.empty() && fixed(layer.back()) && ln[static_cast<size_t>(layer.back()[0])].kind == LNode::kPortOut;
        for (size_t r = 0; r < layer.size(); ++r)
            for (const int v : layer[r]) {
                const LNode& x = ln[static_cast<size_t>(v)];
                depth_of[r] = std::max(depth_of[r], x.along);
                if (x.kind == LNode::kItem && x.ref >= 0) {
                    const Node& n = g.nodes[static_cast<size_t>(x.ref)];
                    depth_of[r] = std::max(depth_of[r], 2 * n.loop_along);  // (its loops' too)
                    // (and its edges' ends, beyond half the gap to the next rank)
                    depth_of[r] = std::max(depth_of[r], x.along + 2 * std::max(0.0f, n.end_room + 6 * u - ranksep / 2));
                }
            }
        {
            float y = 0;
            bool first = true;
            for (size_t r = 0; r < layer.size(); ++r) {
                if ((r == 0 && has_in) || (r + 1 == layer.size() && has_out && layer.size() > 1)) continue;
                if (!first) y += depth_of[r - 1] / 2 + ranksep / 2;
                y += depth_of[r] / 2;
                at[r] = y;
                first = false;
            }
        }
        float lo_a = 0, hi_a = 0, lo_l = 0, hi_l = 0;
        bool any = false;
        for (size_t r = 0; r < layer.size(); ++r)
            for (const int v : layer[r]) {
                const LNode& x = ln[static_cast<size_t>(v)];
                if (x.kind == LNode::kPortIn || x.kind == LNode::kPortOut) continue;
                const float a0 = static_cast<float>(x.pos) - x.across / 2, a1 = static_cast<float>(x.pos) + x.across / 2;
                const float deep = std::max(x.along, x.kind == LNode::kItem && x.ref >= 0 ? 2 * g.nodes[static_cast<size_t>(x.ref)].loop_along : 0.0f);
                const float l0 = at[r] - deep / 2, l1 = at[r] + deep / 2;
                if (!any) lo_a = a0, hi_a = a1, lo_l = l0, hi_l = l1, any = true;
                lo_a = std::min(lo_a, a0), hi_a = std::max(hi_a, a1), lo_l = std::min(lo_l, l0), hi_l = std::max(hi_l, l1);
            }
        // Room for self loops' bulges.
        for (size_t v = 0; v < items; ++v)
            if (loop_room_of(ln[v].ref) > 0) hi_a = std::max(hi_a, static_cast<float>(ln[v].pos) + ln[v].across / 2 + loop_room_of(ln[v].ref));
        // (and before them: a kind that draws its own has them on both sides)
        for (size_t v = 0; v < items; ++v)
            if (ln[v].ref >= 0 && g.nodes[static_cast<size_t>(ln[v].ref)].loop_back > 0)
                lo_a = std::min(lo_a, static_cast<float>(ln[v].pos) - ln[v].across / 2 - g.nodes[static_cast<size_t>(ln[v].ref)].loop_back);
        const bool titled = c >= 0 && !g.clusters[static_cast<size_t>(c)].title.empty() && !(g.clusters[static_cast<size_t>(c)].title.size() == 1 && g.clusters[static_cast<size_t>(c)].title[0].empty());
        float title_w = 0;
        if (titled)
            for (const std::string& t : g.clusters[static_cast<size_t>(c)].title) title_w = std::max(title_w, font.width(t, size, true));
        // Edges that come in through the top of a box laid out down (or go
        // out of one laid out up) pass under its title, which hid them:
        // those within its width moved aside, either side of it, in their
        // order, with the box widened for them if it must be.
        float title_mid = 0;
        bool title_set = false;  // (title_mid: where it is, across, when edges come in beside it)
        if (titled && vert && any) {
            const u8 top_kind = dir == 'U' ? LNode::kPortOut : LNode::kPortIn;
            const float centre = (lo_a + hi_a) / 2, half = title_w / 2 + 8 * u;
            std::vector<LNode*> left, right;
            bool near = false;  // (one beside it, which could cut its corner on the way in)
            for (const int p : port_ln) {
                LNode& x = ln[static_cast<size_t>(p)];
                if (x.kind != top_kind) continue;
                const float off = std::fabs(static_cast<float>(x.pos) - centre);
                if (off < half) (x.pos < centre ? left : right).push_back(&x);
                near = near || off < half + 2 * nodesep;
            }
            if (near) title_mid = centre, title_set = true;
            if (!left.empty() || !right.empty()) {
                auto by_pos = [](const LNode* a, const LNode* b) { return a->pos < b->pos; };
                std::stable_sort(left.begin(), left.end(), by_pos);
                std::stable_sort(right.begin(), right.end(), by_pos);
                for (size_t i = 0; i < left.size(); ++i) left[i]->pos = centre - half - static_cast<float>(left.size() - 1 - i) * edgesep;
                for (size_t i = 0; i < right.size(); ++i) right[i]->pos = centre + half + static_cast<float>(i) * edgesep;
                if (!left.empty()) lo_a = std::min(lo_a, static_cast<float>(left.front()->pos));
                if (!right.empty()) hi_a = std::max(hi_a, static_cast<float>(right.back()->pos));
                lo_a = std::min(lo_a, centre - title_w / 2), hi_a = std::max(hi_a, centre + title_w / 2);
            }
        }
        const float span_a = hi_a - lo_a, span_l = hi_l - lo_l;
        // The box: the content, padded, with the title at the top.
        const float content_w = vert ? span_a : span_l, content_h = vert ? span_l : span_a;
        const float margin = c < 0 ? 8 * u : pad;
        const float title_th = titled ? title_h * static_cast<float>(g.clusters[static_cast<size_t>(c)].title.size()) : 0;
        // (with edges beside the title, room under it for them to turn in)
        const float top = margin + title_th + (titled && g.clusters[static_cast<size_t>(c)].state ? 4 * u : 0) + (title_set ? ranksep * 0.5f : 0);
        LevelSize res;
        res.w = std::max(content_w + 2 * margin, titled ? title_w + 2 * pad : 0);
        res.h = content_h + top + margin;
        if (c >= 0) res.w = std::max(res.w, 60 * u), res.h = std::max(res.h, top + margin + 10 * u);
        const float ox = (res.w - content_w) / 2, oy = top;
        if (c >= 0) g.clusters[static_cast<size_t>(c)].title_x = title_set ? ox + title_mid - lo_a : -1;
        // Layout's (across, along) to this box's (x, y).
        auto place = [&](double a, double l) -> DiagramVec {
            const float ar = static_cast<float>(a) - lo_a, lr = static_cast<float>(l) - lo_l;
            switch (dir) {
                case 'U': return {ox + ar, oy + span_l - lr};
                case 'R': return {ox + lr, oy + ar};
                case 'L': return {ox + span_l - lr, oy + ar};
                default: return {ox + ar, oy + lr};
            }
        };
        // A port's place on this box's border, across at a.
        auto border = [&](double a, bool out) -> DiagramVec {
            const float ar = static_cast<float>(a) - lo_a;
            const bool first = out == (dir == 'U' || dir == 'L');  // (the box's top or left side)
            if (vert) return {ox + ar, first ? 0.0f : res.h};
            return {first ? 0.0f : res.w, oy + ar};
        };
        for (size_t v = 0; v < items; ++v) {
            const LNode& x = ln[v];
            const DiagramVec p = place(x.pos, at[static_cast<size_t>(x.rank)]);
            if (is_cluster(x.ref)) {
                Cluster& cl = g.clusters[static_cast<size_t>(cluster_of(x.ref))];
                const LevelSize& ls = inner[cluster_of(x.ref)];
                cl.w = ls.w, cl.h = ls.h;
                cl.x = p.x - ls.w / 2, cl.y = p.y - ls.h / 2;
            } else {
                Node& n = g.nodes[static_cast<size_t>(x.ref)];
                n.x = p.x, n.y = p.y;
            }
        }
        for (const int p : port_ln) {
            const LNode& x = ln[static_cast<size_t>(p)];
            res.port_off[x.edge] = static_cast<float>(x.pos) - lo_a - (vert ? (res.w / 2 - ox) : (res.h / 2 - oy));
        }
        // The edges' parts here.
        for (size_t q = 0; q < le.size(); ++q) {
            const LEdge& e = le[q];
            Edge& ed = g.edges[static_cast<size_t>(e.edge)];
            Seg seg;
            seg.level = c, seg.depth = lvl_depth;
            const std::vector<int>& ch = chain[q];
            for (size_t i = 0; i < ch.size(); ++i) {
                const LNode& x = ln[static_cast<size_t>(ch[i])];
                if (x.kind == LNode::kPortIn || x.kind == LNode::kPortOut) {
                    // (beside the title: straight down past it first)
                    const bool beside = title_set && x.kind == (dir == 'U' ? LNode::kPortOut : LNode::kPortIn);
                    const DiagramVec b = border(x.pos, x.kind == LNode::kPortOut), past{b.x, pad * 0.5f + title_th + 2 * u};
                    if (beside && i > 0) seg.pts.push_back(past);
                    seg.pts.push_back(b);
                    if (beside && i == 0) seg.pts.push_back(past);
                    if (beside) seg.keep.push_back(past);
                    continue;
                }
                if (x.kind == LNode::kItem && is_cluster(x.ref)) {
                    const LevelSize& ls = inner[cluster_of(x.ref)];
                    const auto it = ls.port_off.find(e.edge);
                    if (it != ls.port_off.end()) {  // (through its port, on its border)
                        const bool out = i == 0;
                        seg.pts.push_back(place(x.pos + it->second, at[static_cast<size_t>(x.rank)] + (out ? 0.5f : -0.5f) * x.along));
                        continue;
                    }
                }
                // (A point between passes its rank straight, as deep as the
                // rank is: it never cuts the corner of a node beside it.)
                const float deep = depth_of[static_cast<size_t>(x.rank)];
                if (x.kind == LNode::kDummy && deep > 0) {
                    seg.pts.push_back(place(x.pos, at[static_cast<size_t>(x.rank)] - deep / 2));
                    seg.pts.push_back(place(x.pos, at[static_cast<size_t>(x.rank)] + deep / 2));
                    continue;
                }
                seg.pts.push_back(place(x.pos, at[static_cast<size_t>(x.rank)]));
                if (x.kind == LNode::kLabel) {
                    ed.label_level = c;
                    ed.label_at = seg.pts.back();
                }
            }
            if (!e.port) ed.mid = std::move(seg);
            else if (ln[static_cast<size_t>(e.u)].kind == LNode::kPortIn) ed.in_b.push_back(std::move(seg));
            else ed.out_a.push_back(std::move(seg));
        }
        return res;
    }

    // ------------------------------------------------ the whole

    // Each level's box, from its own place to the whole's (false if it gave up: why in gave_up).
    bool absolute(float* w, float* h) {
        const LevelSize root = level(-1, g.dir, 0);
        if (!gave_up.empty()) return false;
        *w = root.w, *h = root.h;
        std::vector<DiagramVec> origin(g.clusters.size());
        std::vector<int> order(g.clusters.size());
        for (size_t k = 0; k < order.size(); ++k) order[k] = static_cast<int>(k);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return depth[static_cast<size_t>(a)] < depth[static_cast<size_t>(b)]; });
        for (const int k : order) {
            Cluster& cl = g.clusters[static_cast<size_t>(k)];
            const DiagramVec base = cl.parent >= 0 ? origin[static_cast<size_t>(cl.parent)] : DiagramVec{};
            cl.x += base.x, cl.y += base.y;
            origin[static_cast<size_t>(k)] = {cl.x, cl.y};
        }
        auto at = [&](int lvl) { return lvl >= 0 ? origin[static_cast<size_t>(lvl)] : DiagramVec{}; };
        for (Node& n : g.nodes) {
            if (n.dead) continue;
            const DiagramVec o = at(n.cluster);
            n.x += o.x, n.y += o.y;
        }
        for (Edge& e : g.edges) {
            for (Seg* s : {&e.mid}) {
                const DiagramVec o = at(s->level);
                for (DiagramVec& p : s->pts) p.x += o.x, p.y += o.y;
            }
            for (std::vector<Seg>* list : {&e.out_a, &e.in_b})
                for (Seg& s : *list) {
                    const DiagramVec o = at(s.level);
                    for (DiagramVec& p : s.pts) p.x += o.x, p.y += o.y;
                    for (DiagramVec& p : s.keep) p.x += o.x, p.y += o.y;
                }
            if (e.label_level >= -1 && !e.label.empty()) {
                const DiagramVec o = at(e.label_level);
                e.label_at.x += o.x, e.label_at.y += o.y;
            }
        }
        return true;
    }
};

// ---------------------------------------------------------------- drawing

// Each node's and subgraph's style: classDef default, its classes, its own style lines.
void resolve_styles(Graph& g) {
    for (const auto& [ids, cls] : g.class_of)
        for (const std::string& id : ids) {
            if (const auto it = g.ids.find(id); it != g.ids.end()) g.nodes[static_cast<size_t>(it->second)].classes.push_back(cls);
            if (const auto it = g.cluster_ids.find(id); it != g.cluster_ids.end()) g.clusters[static_cast<size_t>(it->second)].classes.push_back(cls);
        }
    const auto def = g.classes.find("default");
    for (Node& n : g.nodes) {
        Style s;
        if (def != g.classes.end()) s.over(def->second);
        for (const std::string& c : n.classes)
            if (const auto it = g.classes.find(c); it != g.classes.end()) s.over(it->second);
        s.over(n.style);
        n.style = s;
    }
    for (Cluster& cl : g.clusters)
        for (const std::string& c : cl.classes)
            if (const auto it = g.classes.find(c); it != g.classes.end()) cl.style.over(it->second);
    for (const auto& [id, s] : g.styles) {
        if (const auto it = g.ids.find(id); it != g.ids.end()) g.nodes[static_cast<size_t>(it->second)].style.over(s);
        if (const auto it = g.cluster_ids.find(id); it != g.cluster_ids.end()) g.clusters[static_cast<size_t>(it->second)].style.over(s);
    }
}

struct Ink {
    DiagramColour node_fill, node_stroke, text, edge, label_fill, cluster_fill, cluster_stroke, note_fill, note_stroke, dot;
};

DiagramColour readable_on(DiagramColour fill, const DiagramPalette& p) {
    if (fill.none() || fill.a < 0.5f) return p.of(kMdText);
    const float lum = fill.r * 0.3f + fill.g * 0.59f + fill.b * 0.11f;
    return lum > 0.55f ? DiagramColour{0.1f, 0.1f, 0.12f, 1} : DiagramColour{0.96f, 0.96f, 0.97f, 1};
}

DiagramVec axis_of(char dir) { return dir == 'U' ? DiagramVec{0, -1} : dir == 'R' ? DiagramVec{1, 0} : dir == 'L' ? DiagramVec{-1, 0} : DiagramVec{0, 1}; }

// Where an edge's end is: a node's box and shape, or a subgraph's.
void box_of(const Graph& g, int ref, float* x, float* y, float* bw, float* bh, u8* shape) {
    if (is_cluster(ref)) {
        const Cluster& cl = g.clusters[static_cast<size_t>(cluster_of(ref))];
        *x = cl.x, *y = cl.y, *bw = cl.w, *bh = cl.h, *shape = kShapeRect;
    } else {
        const Node& n = g.nodes[static_cast<size_t>(ref)];
        *x = n.x - n.w / 2, *y = n.y - n.h / 2, *bw = n.w, *bh = n.h, *shape = n.shape;
    }
}

// Each subgraph's title: its box, top left and bottom right (none: zero wide).
std::vector<std::pair<DiagramVec, DiagramVec>> titles_of(const Graph& g, const Layout& lay) {
    const float u = lay.u;
    std::vector<std::pair<DiagramVec, DiagramVec>> titles(g.clusters.size());
    for (size_t k = 0; k < g.clusters.size(); ++k) {
        const Cluster& cl = g.clusters[k];
        if (cl.title.empty() || (cl.title.size() == 1 && cl.title[0].empty())) continue;
        float tw = 0;
        for (const std::string& t : cl.title) tw = std::max(tw, lay.font.width(t, lay.size, true));
        const float mid = cl.title_x >= 0 ? cl.x + cl.title_x : cl.x + cl.w / 2, top = cl.y + lay.pad * 0.5f;
        titles[k] = {{mid - tw / 2 - 4 * u, top}, {mid + tw / 2 + 4 * u, top + lay.title_h * static_cast<float>(cl.title.size()) - 2 * u}};
    }
    return titles;
}

// An edge's line: its points from a to b, and the way it leaves a and
// meets b (along the ranks; across them at a diamond's corner).
struct Route {
    std::vector<DiagramVec> pts;
    DiagramVec dir_a, dir_b;
};

// Each edge's line, from a to b: out of a's subgraphs, across, into b's,
// straightened where nothing is in the way, its ends on its nodes' borders
// (none for a loop; a hidden one's not on them).
std::vector<Route> routes(const Graph& g, const Layout& lay) {
    const float u = lay.u;
    const std::vector<std::pair<DiagramVec, DiagramVec>> titles = titles_of(g, lay);
    std::vector<Route> lines(g.edges.size());
    long long tries = 40'000'000;  // (straightening's work, at most, for all of them: past it, they keep their points)
    for (size_t k = 0; k < g.edges.size(); ++k) {
        const Edge& e = g.edges[k];
        if (!e.laid || e.from == e.to) continue;
        std::vector<DiagramVec>& pts = lines[k].pts;
        auto add = [&](const std::vector<DiagramVec>& s) {
            for (const DiagramVec& q : s)
                if (pts.empty() || std::fabs(pts.back().x - q.x) + std::fabs(pts.back().y - q.y) > 0.01f) pts.push_back(q);
        };
        std::vector<Seg> outs = e.out_a, ins = e.in_b;
        std::stable_sort(outs.begin(), outs.end(), [](const Seg& a, const Seg& b) { return a.depth > b.depth; });
        std::stable_sort(ins.begin(), ins.end(), [](const Seg& a, const Seg& b) { return a.depth < b.depth; });
        std::vector<DiagramVec> keep;  // (ports and the label: the line goes through them)
        for (const Seg& s : outs) add(s.pts), keep.push_back(pts.back()), keep.insert(keep.end(), s.keep.begin(), s.keep.end());
        add(e.mid.pts);
        for (const Seg& s : ins) keep.push_back(s.pts.empty() ? DiagramVec{} : s.pts.front()), keep.insert(keep.end(), s.keep.begin(), s.keep.end()), add(s.pts);
        if (!e.label.empty() && e.label_w > 0) keep.push_back(e.label_at);
        if (pts.size() < 3) continue;
        // Straightened: the points between left out wherever a straight line
        // from the last one kept clears every other node, subgraph and label
        // (with room to spare), so that a long edge is one sweep, not steps.
        std::vector<std::pair<DiagramVec, DiagramVec>> walls;  // (boxes, top left and bottom right)
        const float spare = 7 * lay.u;
        for (const Node& n : g.nodes)
            if (!n.dead && &n - g.nodes.data() != e.a && &n - g.nodes.data() != e.b)
                walls.push_back({{n.x - n.w / 2 - spare, n.y - n.h / 2 - spare}, {n.x + n.w / 2 + spare, n.y + n.h / 2 + spare}});
        for (size_t c = 0; c < g.clusters.size(); ++c) {
            const int ref = as_cluster(static_cast<int>(c));
            if (ref == e.a || ref == e.b || lay.inside(e.a, static_cast<int>(c)) || lay.inside(e.b, static_cast<int>(c))) continue;
            const Cluster& cl = g.clusters[c];
            walls.push_back({{cl.x - spare, cl.y - spare}, {cl.x + cl.w + spare, cl.y + cl.h + spare}});
        }
        for (const auto& [lo, hi] : titles)
            if (hi.x > lo.x) walls.push_back({{lo.x - spare / 2, lo.y - spare / 2}, {hi.x + spare / 2, hi.y + spare / 2}});
        for (const Edge& o : g.edges)
            if (&o != &e && !o.label.empty() && o.label_w > 0 && o.from != o.to)
                walls.push_back({{o.label_at.x - o.label_w / 2 - spare, o.label_at.y - o.label_h / 2 - spare}, {o.label_at.x + o.label_w / 2 + spare, o.label_at.y + o.label_h / 2 + spare}});
        const long long cost = static_cast<long long>(walls.size() * pts.size() * pts.size());
        if (cost > 4'000'000 || cost > tries || lay.style.stop.stop_requested()) continue;
        tries -= cost;
        auto clear = [&](DiagramVec a, DiagramVec b) {
            for (const auto& [lo, hi] : walls) {
                // (Liang and Barsky's clipping: does the line meet the box at all)
                float t0 = 0, t1 = 1;
                const float dx = b.x - a.x, dy = b.y - a.y;
                const float pq[4][2] = {{-dx, a.x - lo.x}, {dx, hi.x - a.x}, {-dy, a.y - lo.y}, {dy, hi.y - a.y}};
                bool out = false;
                for (const auto& [pp, q] : pq) {
                    if (pp == 0) {
                        if (q < 0) out = true;
                        continue;
                    }
                    const float r = q / pp;
                    if (pp < 0) t0 = std::max(t0, r);
                    else t1 = std::min(t1, r);
                }
                if (!out && t0 <= t1) return false;
            }
            return true;
        };
        auto kept = [&](DiagramVec q) {
            for (const DiagramVec& kp : keep)
                if (std::fabs(kp.x - q.x) + std::fabs(kp.y - q.y) < 0.05f) return true;
            return false;
        };
        std::vector<DiagramVec> out{pts.front()};
        size_t i = 0;
        while (i + 1 < pts.size()) {
            size_t j = i + 1;
            for (size_t t = i + 1; t < pts.size(); ++t) {
                if (!clear(pts[i], pts[t])) break;
                j = t;
                if (kept(pts[t])) break;
            }
            out.push_back(pts[j]);
            i = j;
        }
        pts = std::move(out);
    }
    // Where on its side of a node each end goes: the edges leaving (or
    // meeting) the same side spread along it, in the order of where they go;
    // one alone a little off the middle towards where it goes.
    std::map<std::pair<size_t, bool>, float> spread;
    std::map<std::pair<size_t, bool>, int> corner;  // (an end at a diamond's left corner, -1, or right, 1)
    // (An end at a subgraph that the other end is in: at its own port, on its border, as it is.)
    auto own_end = [&](const Edge& e, bool a) {
        const int ref = a ? e.a : e.b, other = a ? e.b : e.a;
        return e.own && is_cluster(ref) && lay.inside(other, cluster_of(ref));
    };
    {
        std::map<std::pair<int, bool>, std::vector<std::pair<float, size_t>>> sides;
        for (size_t k = 0; k < g.edges.size(); ++k) {
            const std::vector<DiagramVec>& pts = lines[k].pts;
            if (pts.size() < 2 || g.edges[k].line == kInvisible) continue;
            const DiagramVec axis = axis_of(g.edges[k].dir), across{std::fabs(axis.y), std::fabs(axis.x)};
            auto toward = [&](DiagramVec c, DiagramVec t) { return (t.x - c.x) * across.x + (t.y - c.y) * across.y; };
            if (!own_end(g.edges[k], true)) sides[{g.edges[k].a, true}].push_back({toward(pts.front(), pts[1]), k});
            if (!own_end(g.edges[k], false)) sides[{g.edges[k].b, false}].push_back({toward(pts.back(), pts[pts.size() - 2]), k});
        }
        for (auto& [side, list] : sides) {
            float bx, by, bw, bh;
            u8 shape;
            box_of(g, side.first, &bx, &by, &bw, &bh, &shape);
            const bool vert = Layout::vertical(g.edges[list[0].second].dir);
            const float span = vert ? bw : bh;
            const bool dot = shape == kShapeStart || shape == kShapeEnd;
            const float share = dot ? 0.08f : shape == kShapeDiamond ? (list.size() > 1 ? 0.2f : 0.06f) : shape == kShapeCircle || shape == kShapeDoubleCircle ? 0.22f : list.size() >= 3 ? 0.4f : 0.32f;
            const float most = span * share;
            std::stable_sort(list.begin(), list.end());
            // A diamond's: one going off further left than its left corner
            // leaves from that corner, one further right from its right; the
            // rest from its tip (not its slanted sides).
            if (shape == kShapeDiamond && list.size() > 1) {
                if (list.back().first > span * 0.6f) corner[{list.back().second, side.second}] = 1, list.pop_back();
                if (list.front().first < -span * 0.6f) corner[{list.front().second, side.second}] = -1, list.erase(list.begin());
                for (size_t i = 0; i < list.size(); ++i)
                    spread[{list[i].second, side.second}] = std::clamp((static_cast<float>(i) - static_cast<float>(list.size() - 1) / 2) * 5 * u, -span * 0.12f, span * 0.12f);
                continue;
            }
            const size_t n = list.size();
            for (size_t i = 0; i < n; ++i) {
                float off = std::clamp(list[i].first * 0.5f, -most, most);
                if (n > 1) off = -most + 2 * most * (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
                spread[{list[i].second, side.second}] = off;
            }
        }
    }
    for (size_t k = 0; k < g.edges.size(); ++k) {
        const Edge& e = g.edges[k];
        Route& r = lines[k];
        std::vector<DiagramVec>& pts = r.pts;
        if (!e.laid || e.line == kInvisible || e.from == e.to || pts.size() < 2) continue;
        const DiagramVec axis = axis_of(e.dir), across{std::fabs(axis.y), std::fabs(axis.x)};
        // Each end on its node's border: where the edge leaves (or meets) it
        // along the axis, off the middle as far as it was spread.
        auto attach = [&](int ref, DiagramVec centre, bool start) {
            float bx, by, bw, bh;
            u8 shape;
            box_of(g, ref, &bx, &by, &bw, &bh, &shape);
            const float off = spread[{k, start}];
            const DiagramVec base{centre.x + across.x * off, centre.y + across.y * off};
            const float far = (axis.x ? bw : bh) + 10;
            const float sgn = start ? 1.0f : -1.0f;
            const DiagramVec from{base.x + axis.x * far * sgn, base.y + axis.y * far * sgn};
            return diagram_shape_hit(shape, bx, by, bw, bh, u, from, base);
        };
        // (at a diamond's corner: there, leaving or meeting it across)
        auto at_corner = [&](int ref, bool start_end, DiagramVec* at, DiagramVec* dir) {
            const auto it = corner.find({k, start_end});
            if (it == corner.end()) return false;
            float bx, by, bw, bh;
            u8 shape;
            box_of(g, ref, &bx, &by, &bw, &bh, &shape);
            const float side = static_cast<float>(it->second);
            *at = {bx + bw / 2 + across.x * side * bw / 2, by + bh / 2 + across.y * side * bh / 2};
            *dir = {across.x * side * (start_end ? 1.0f : -1.0f), across.y * side * (start_end ? 1.0f : -1.0f)};
            return true;
        };
        DiagramVec start, end;
        r.dir_a = r.dir_b = axis;
        if (!at_corner(e.a, true, &start, &r.dir_a)) start = own_end(e, true) ? pts.front() : attach(e.a, pts.front(), true);
        if (!at_corner(e.b, false, &end, &r.dir_b)) end = own_end(e, false) ? pts.back() : attach(e.b, pts.back(), false);
        pts.front() = start, pts.back() = end;
    }
    return lines;
}

// A loop from a node or subgraph to itself, beside it: where it leaves and
// comes back, and its curve's two control points between.
struct Loop {
    DiagramVec s, c1, c2, t;
};
Loop loop_of(const Graph& g, const Edge& e, float u) {
    float bx, by, bw, bh;
    u8 shape;
    box_of(g, e.from, &bx, &by, &bw, &bh, &shape);
    const bool vert = Layout::vertical(e.dir);
    const DiagramVec out = vert ? DiagramVec{1, 0} : DiagramVec{0, 1}, side = vert ? DiagramVec{0, 1} : DiagramVec{1, 0};
    const DiagramVec mid{bx + bw / 2, by + bh / 2};
    const float span = vert ? bh : bw, reach = (vert ? bw : bh) / 2;
    const float nth = static_cast<float>(e.loop);
    const float half = std::min(span * (0.35f + 0.06f * nth), (11 + 7 * nth) * u), bulge = (Layout::kLoopReach + Layout::kLoopStep * nth) * u;
    // (where a line out from its middle, so far along its side, meets its outline)
    auto on_side = [&](float along) {
        const DiagramVec in{mid.x + side.x * along, mid.y + side.y * along};
        const DiagramVec far{in.x + out.x * (reach + 20), in.y + out.y * (reach + 20)};
        return diagram_shape_hit(shape, bx, by, bw, bh, u, far, in);
    };
    Loop l;
    l.s = on_side(-half), l.t = on_side(half);
    // Out of s and round into t, square to the side; the curve's
    // furthest is three quarters of the way to its handles.
    auto proj = [&](DiagramVec v) { return v.x * out.x + v.y * out.y; };
    const float apex = std::max(proj(l.s), proj(l.t)) + bulge, wide = half * 0.7f;
    const float hs = (apex - proj(l.s)) / 0.75f, ht = (apex - proj(l.t)) / 0.75f;
    l.c1 = {l.s.x + out.x * hs - side.x * wide, l.s.y + out.y * hs - side.y * wide}, l.c2 = {l.t.x + out.x * ht + side.x * wide, l.t.y + out.y * ht + side.y * wide};
    return l;
}

// Each node's and subgraph's loops: how many, and their labels (how
// tall, one under another, and how far down those placed so far go).
struct LoopLabels {
    int loops = 0;
    float tall = 0, done = 0;
};
std::map<int, LoopLabels> loop_labels_of(const Graph& g, float u) {
    std::map<int, LoopLabels> all;
    for (const Edge& e : g.edges)
        if (e.laid && e.from == e.to) {
            LoopLabels& ll = all[e.from];
            ll.loops = std::max(ll.loops, e.loop + 1);
            if (!e.label.empty() && e.label_w > 0 && e.line != kInvisible) ll.tall += e.label_h + (ll.tall > 0 ? 2 * u : 0);
        }
    return all;
}
// The middle of a loop's label: beyond the outermost of its item's loops,
// one under another (the next one's place moves on).
DiagramVec loop_label_at(const Graph& g, const Edge& e, float u, LoopLabels& ll) {
    float bx, by, bw, bh;
    u8 shape;
    box_of(g, e.from, &bx, &by, &bw, &bh, &shape);
    const bool vert = Layout::vertical(e.dir);
    const DiagramVec mid{bx + bw / 2, by + bh / 2};
    const float beyond = (vert ? mid.x + bw / 2 : mid.y + bh / 2) + (Layout::kLoopReach + Layout::kLoopStep * static_cast<float>(ll.loops - 1)) * u + 6 * u;
    DiagramVec at;
    if (vert) at = {beyond + e.label_w / 2, mid.y - ll.tall / 2 + ll.done + e.label_h / 2};
    else at = {mid.x, beyond + ll.done + e.label_h / 2};
    ll.done += e.label_h + 2 * u;
    return at;
}

// A graph with its nodes and its edges' lines put in place.
struct Laid {
    Graph g;
    float w = 0, h = 0;
    std::vector<Route> lines;
};

// What of a graph (its styles resolved) its layout is worked out from: all
// but its colours, the widths of its lines and their dashes.
std::string layout_key(const Graph& g, const DiagramStyle& style, bool compact) {
    std::string k;
    auto num = [&](auto v) { k.append(reinterpret_cast<const char*>(&v), sizeof v); };
    auto text = [&](const std::string& s) { num(s.size()), k += s; };
    auto texts = [&](const std::vector<std::string>& ss) {
        num(ss.size());
        for (const std::string& s : ss) text(s);
    };
    auto look = [&](const Style& s) { num(s.bold), num(s.head_from), num(s.head_to), text(s.word_from), text(s.word_to); };
    text(style.font->path()), num(style.font->index()), num(style.size), num(compact);
    num(g.dir), num(g.state), num(g.layered), num(g.sep), look(g.link_default);
    num(g.nodes.size());
    for (const Node& n : g.nodes) text(n.id), texts(n.lines), num(n.shape), num(n.dead), num(n.cluster), look(n.style), num(n.note_of), num(n.note_left), num(n.end_room), num(n.fixed), num(n.w), num(n.h);
    num(g.edges.size());
    for (const Edge& e : g.edges) num(e.from), num(e.to), texts(e.label), num(e.line), num(e.head_from), num(e.head_to), num(e.minlen), look(e.style), num(e.end_reach), num(e.end_half), num(e.end_word);
    num(g.clusters.size());
    for (const Cluster& c : g.clusters) text(c.id), texts(c.title), num(c.parent), num(c.dir), num(c.state), look(c.style);
    return k;
}

// The graph laid out, or as it was laid out before (its styles its own).
bool put_in_place(Laid* l, const DiagramStyle& style, bool compact, std::string* err) {
    std::string key;
    if (style.kept) {
        key = layout_key(l->g, style, compact);
        if (const auto was = std::static_pointer_cast<const Laid>(style.kept->find(key))) {
            Graph now = std::move(l->g);
            *l = *was;
            for (size_t k = 0; k < now.nodes.size(); ++k) l->g.nodes[k].style = std::move(now.nodes[k].style);
            for (size_t k = 0; k < now.edges.size(); ++k) l->g.edges[k].style = std::move(now.edges[k].style);
            for (size_t k = 0; k < now.clusters.size(); ++k) l->g.clusters[k].style = std::move(now.clusters[k].style);
            l->g.link_default = std::move(now.link_default);
            return true;
        }
    }
    Layout lay(l->g, style, *style.font, compact);
    if (!lay.absolute(&l->w, &l->h)) {
        *err = lay.gave_up;
        return false;
    }
    l->lines = routes(l->g, lay);
    if (style.stop.stop_requested()) {
        *err = "stopped";
        return false;
    }
    if (style.kept) style.kept->keep(std::move(key), std::make_shared<const Laid>(*l));
    return true;
}

void draw(Graph& g, const Layout& lay, const std::vector<Route>& lines, const DiagramStyle& style, float w, float h, Drawing* d, DiagramGeometry* geo) {
    const DiagramPalette& p = style.palette;
    const DiagramFont& font = *style.font;
    const float u = lay.u, size = lay.size, line = lay.line;
    const bool dark = p.dark();
    Ink ink;
    ink.node_fill = p.tone(kMdBorder, dark ? 0.17f : 0.11f);
    ink.node_stroke = p.tone(kMdBorder, dark ? 0.8f : 0.75f);
    ink.text = p.of(kMdText);
    ink.edge = p.tone(kMdText, dark ? 0.55f : 0.6f);
    ink.label_fill = p.tone(kMdText, dark ? 0.12f : 0.08f);
    ink.cluster_fill = p.tone(kMdAccent, dark ? 0.06f : 0.045f);
    ink.cluster_stroke = p.tone(kMdAccent, dark ? 0.4f : 0.45f);
    ink.note_fill = p.tone(kMdSlice1, dark ? 0.2f : 0.16f);
    ink.note_stroke = p.tone(kMdSlice1, 0.7f);
    ink.dot = p.of(kMdText);
    const float stroke_w = 1.3f * u, edge_w = 1.5f * u;
    d->w = w, d->h = h;
    if (geo) geo->edges = static_cast<int>(std::count_if(g.edges.begin(), g.edges.end(), [](const Edge& e) { return e.line != kInvisible; }));

    auto text_block = [&](const std::vector<std::string>& words, float cx, float cy, DiagramColour c, bool bold) {
        const float th = static_cast<float>(words.size()) * line;
        float y = cy - th / 2 + (line - font.ascent(size) - font.descent(size)) / 2 + font.ascent(size);
        for (const std::string& l : words) {
            d->text(l, cx, y, size, c, font, 1, bold);
            y += line;
        }
    };

    // Subgraphs, the outer first.
    std::vector<int> order(g.clusters.size());
    for (size_t k = 0; k < order.size(); ++k) order[k] = static_cast<int>(k);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return lay.depth[static_cast<size_t>(a)] < lay.depth[static_cast<size_t>(b)]; });
    for (const int k : order) {
        const Cluster& cl = g.clusters[static_cast<size_t>(k)];
        RasterPath box;
        box.rect(cl.x, cl.y, cl.w, cl.h, (cl.state ? 9 : 5) * u);
        const DiagramColour fill = !cl.style.fill.none() ? cl.style.fill : cl.state ? p.tone(kMdBorder, dark ? 0.07f : 0.05f) : ink.cluster_fill;
        const DiagramColour stroke = !cl.style.stroke.none() ? cl.style.stroke : cl.state ? ink.node_stroke : ink.cluster_stroke;
        d->shape(std::move(box), fill, stroke, cl.style.width >= 0 ? cl.style.width * u : stroke_w, cl.style.dash);
        if (cl.state && !cl.title.empty()) {
            const float band = lay.title_h * static_cast<float>(cl.title.size()) + lay.pad * 0.5f;
            RasterPath rule;
            rule.move_to(cl.x, cl.y + band), rule.line_to(cl.x + cl.w, cl.y + band);
            d->shape(std::move(rule), {}, stroke, stroke_w);
        }
        if (geo) geo->boxes.push_back({"cluster", cl.id, cl.x, cl.y, cl.w, cl.h});
    }

    // Edges.
    struct LabelAt {
        const Edge* e;
        DiagramVec at;
    };
    std::vector<LabelAt> labels;
    const std::vector<std::pair<DiagramVec, DiagramVec>> titles = titles_of(g, lay);
    std::map<int, LoopLabels> loop_labels = loop_labels_of(g, u);
    for (size_t k = 0; k < g.edges.size(); ++k) {
        Edge& e = g.edges[k];
        if (!e.laid || e.line == kInvisible) continue;
        Style es = g.link_default;
        es.over(e.style);
        const DiagramColour colour = !es.stroke.none() ? es.stroke : ink.edge;
        float width = es.width >= 0 ? es.width * u : e.line == kThick ? edge_w * 2.3f : edge_w;
        std::vector<float> dash = es.dash;
        for (float& v : dash) v *= u;
        if (dash.empty() && e.line == kDotted) dash = {2.2f * edge_w, 2.4f * edge_w};
        const float head = 8 * u + width * 1.6f;
        // Its tips: at the end the original arrow points to (to), and from.
        const u8 head_from = es.head_from != 255 ? es.head_from : e.head_from, head_to = es.head_to != 255 ? es.head_to : e.head_to;
        const u8 head_a = e.reversed ? head_to : head_from, head_b = e.reversed ? head_from : head_to;
        if (e.from == e.to) {  // a loop, beside its node or subgraph
            const Loop lp = loop_of(g, e, u);
            const DiagramVec s = lp.s, t = lp.t, c1 = lp.c1, c2 = lp.c2;
            DiagramVec dir{t.x - c2.x, t.y - c2.y};
            const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
            dir = {dir.x / len, dir.y / len};
            const float back = diagram_head(*d, head_b, t, dir, head, colour, width);
            DiagramVec leave{c1.x - s.x, c1.y - s.y};
            const float leave_len = std::sqrt(leave.x * leave.x + leave.y * leave.y);
            leave = {leave.x / leave_len, leave.y / leave_len};
            const float back_s = diagram_head(*d, head_a, s, {-leave.x, -leave.y}, head, colour, width);
            RasterPath path;
            const DiagramVec s2{s.x + leave.x * back_s, s.y + leave.y * back_s};
            path.move_to(s2.x, s2.y);
            path.cubic_to(c1.x, c1.y, c2.x, c2.y, t.x - dir.x * back, t.y - dir.y * back);
            if (geo) {
                const std::string name = is_cluster(e.from) ? g.clusters[static_cast<size_t>(cluster_of(e.from))].id : g.nodes[static_cast<size_t>(e.from)].id;
                DiagramGeometry::Line gl{name, name, diagram_sample(path, 12)};
                gl.pts.front() = {s.x, s.y}, gl.pts.back() = {t.x, t.y};
                geo->lines.push_back(std::move(gl));
            }
            d->shape(std::move(path), {}, colour, width, dash, RasterStroke::kRound);
            if (!e.label.empty() && e.label_w > 0) labels.push_back({&e, loop_label_at(g, e, u, loop_labels[e.from])});
            continue;
        }
        const std::vector<DiagramVec>& pts = lines[k].pts;
        if (pts.size() < 2) continue;
        const DiagramVec axis = axis_of(e.dir), dir_a = lines[k].dir_a, dir_b = lines[k].dir_b;
        const DiagramVec start = pts.front(), end = pts.back();
        // Heads: the line stops short of a tip by the head's length.
        const float back_b = diagram_head(*d, head_b, end, dir_b, head, colour, width);
        const float back_a = diagram_head(*d, head_a, start, {-dir_a.x, -dir_a.y}, head, colour, width);
        std::vector<DiagramVec> line_pts = pts;
        line_pts.front() = {start.x + dir_a.x * back_a, start.y + dir_a.y * back_a};
        line_pts.back() = {end.x - dir_b.x * back_b, end.y - dir_b.y * back_b};
        RasterPath path;
        diagram_curve(line_pts, dir_a, dir_b, &path, axis);
        if (geo) {
            const int from = e.reversed ? e.b : e.a, to = e.reversed ? e.a : e.b;
            auto name = [&](int ref) { return is_cluster(ref) ? g.clusters[static_cast<size_t>(cluster_of(ref))].id : g.nodes[static_cast<size_t>(ref)].id; };
            DiagramGeometry::Line gl{name(from), name(to), diagram_sample(path, 16)};
            gl.pts.front() = {start.x, start.y}, gl.pts.back() = {end.x, end.y};
            if (e.reversed) std::reverse(gl.pts.begin(), gl.pts.end());
            geo->lines.push_back(std::move(gl));
        }
        d->shape(std::move(path), {}, colour, width, dash, dash.empty() ? RasterStroke::kButt : RasterStroke::kRound);
        // The words beside its ends (how many: "1", "0..*"), out past the head.
        auto word = [&](const std::string& text, DiagramVec tip, DiagramVec out, float back) {
            if (text.empty()) return;
            const float small = size * 0.88f, tw = font.width(text, small), along = std::max(back, 4 * u) + 3 * u;
            const bool across = std::fabs(out.x) > std::fabs(out.y);  // (the line runs across: over it; down: right of it)
            const float x = across ? tip.x + (out.x > 0 ? along : -along - tw) : tip.x + 7 * u;
            const float y = across ? tip.y - 5 * u : tip.y + (out.y > 0 ? along + font.ascent(small) * 0.8f : -along);
            d->text(text, x, y, small, ink.text, font);
            if (geo) geo->boxes.push_back({"end", text, x, y - font.ascent(small), tw, font.line(small)});
        };
        word(e.reversed ? es.word_to : es.word_from, start, dir_a, back_a);
        word(e.reversed ? es.word_from : es.word_to, end, {-dir_b.x, -dir_b.y}, back_b);
        if (!e.label.empty() && e.label_level >= -1 && e.label_w > 0) labels.push_back({&e, e.label_at});
    }
    // Notes' lines to what they are beside.
    for (const Node& n : g.nodes) {
        if (n.dead || n.note_of == -1) continue;
        float bx, by, bw, bh;
        u8 shape;
        box_of(g, n.note_of, &bx, &by, &bw, &bh, &shape);
        const DiagramVec tc{bx + bw / 2, by + bh / 2}, nc{n.x, n.y};
        const DiagramVec a = diagram_shape_hit(kShapeNote, n.x - n.w / 2, n.y - n.h / 2, n.w, n.h, u, tc, nc);
        const DiagramVec b = diagram_shape_hit(shape, bx, by, bw, bh, u, nc, tc);
        RasterPath path;
        path.move_to(a.x, a.y), path.line_to(b.x, b.y);
        d->shape(std::move(path), {}, ink.note_stroke, stroke_w, {3 * u, 3 * u});
    }

    // Subgraphs' titles, over the edges that pass under them.
    for (const int k : order) {
        const Cluster& cl = g.clusters[static_cast<size_t>(k)];
        if (cl.title.empty() || (cl.title.size() == 1 && cl.title[0].empty())) continue;
        const DiagramColour fill = !cl.style.fill.none() ? cl.style.fill : cl.state ? p.tone(kMdBorder, dark ? 0.07f : 0.05f) : ink.cluster_fill;
        const DiagramColour tc = !cl.style.text.none() ? cl.style.text : !cl.style.fill.none() ? readable_on(cl.style.fill, p) : ink.text;
        const auto& [lo, hi] = titles[static_cast<size_t>(k)];
        RasterPath back;
        back.rect(lo.x, lo.y, hi.x - lo.x, hi.y - lo.y, 3 * u);
        d->shape(std::move(back), fill);
        text_block(cl.title, (lo.x + hi.x) / 2, (lo.y + hi.y) / 2, tc, true);
        if (geo) geo->boxes.push_back({"title", cl.id, lo.x, lo.y, hi.x - lo.x, hi.y - lo.y});
    }

    // A table's words: its name in a band, its lines from the left in their
    // columns (all but the first quieter), its rules.
    auto table = [&](const Node& n, const Layout& l, float x, float y, DiagramColour tc, DiagramColour stroke, float sw, DiagramColour band) {
        const Layout::TableSize t = l.table_size(n);
        const float lift = (line - font.ascent(size) - font.descent(size)) / 2 + font.ascent(size);
        const DiagramColour quiet = !n.style.text.none() || !n.style.fill.none() ? tc : p.tone(kMdText, dark ? 0.68f : 0.72f);
        float yy = y + 0.6f * lay.py;
        const size_t rule = static_cast<size_t>(std::find(n.lines.begin(), n.lines.end(), "---") - n.lines.begin());
        if (rule < n.lines.size() && !band.none()) {
            const float bh = yy - y + static_cast<float>(rule) * line + Layout::kTableRule * u / 2, r = 3 * u;
            RasterPath b;
            b.move_to(x, y + bh), b.line_to(x, y + r);
            b.quad_to(x, y, x + r, y), b.line_to(x + n.w - r, y), b.quad_to(x + n.w, y, x + n.w, y + r), b.line_to(x + n.w, y + bh);
            b.close();
            d->shape(std::move(b), band, stroke, sw);
        }
        for (size_t k = 0; k < n.lines.size(); ++k) {
            const std::string& s = n.lines[k];
            if (s == "---") {
                RasterPath r;
                const float ry = yy + Layout::kTableRule * u / 2;
                r.move_to(x, ry), r.line_to(x + n.w, ry);
                d->shape(std::move(r), {}, stroke, sw * 0.85f);
                yy += Layout::kTableRule * u;
                continue;
            }
            if (k < rule && rule < n.lines.size()) {
                d->text(s, n.x, yy + lift, size, tc, font, 1, true);
            } else {
                float cx = x + 0.8f * lay.px;
                size_t c = 0;
                for (size_t at = 0; at <= s.size(); ++c) {
                    const size_t tab = std::min(s.find('\t', at), s.size());
                    d->text(std::string_view(s).substr(at, tab - at), cx, yy + lift, size, c ? quiet : tc, font);
                    if (c < t.cols.size()) cx += t.cols[c] + Layout::kTableGap * u;
                    at = tab + 1;
                }
            }
            yy += line;
        }
    };

    // Nodes.
    for (const Node& n : g.nodes) {
        if (n.dead) continue;
        const float x = n.x - n.w / 2, y = n.y - n.h / 2;
        if (geo) geo->boxes.push_back({"node", n.id, x, y, n.w, n.h});
        RasterPath outline;
        diagram_shape(n.shape, x, y, n.w, n.h, u, &outline);
        const float sw = n.style.width >= 0 ? n.style.width * u : stroke_w;
        std::vector<float> dash = n.style.dash;
        for (float& v : dash) v *= u;
        // (a mark in a filled box: as its words are, to be seen on it)
        DiagramColour mark = ink.dot;
        for (int c = n.cluster; c >= 0; c = g.clusters[static_cast<size_t>(c)].parent)
            if (const DiagramColour under = g.clusters[static_cast<size_t>(c)].style.fill; !under.none()) {
                mark = readable_on(under, p);
                break;
            }
        switch (n.shape) {
            case kShapeStart:
            case kShapeBar: d->shape(std::move(outline), !n.style.fill.none() ? n.style.fill : mark); continue;
            case kShapeEnd: {
                d->shape(std::move(outline), {}, !n.style.stroke.none() ? n.style.stroke : mark, sw * 1.2f);
                RasterPath dot;
                dot.ellipse(n.x, n.y, n.w * 0.3f, n.h * 0.3f);
                d->shape(std::move(dot), !n.style.fill.none() ? n.style.fill : mark);
                continue;
            }
            default: break;
        }
        const bool note = n.shape == kShapeNote;
        const DiagramColour fill = !n.style.fill.none() ? n.style.fill : note ? ink.note_fill : ink.node_fill;
        const DiagramColour stroke = !n.style.stroke.none() ? n.style.stroke : note ? ink.note_stroke : ink.node_stroke;
        const DiagramColour tc = !n.style.text.none() ? n.style.text : !n.style.fill.none() && !diagram_marked(n.shape) ? readable_on(n.style.fill, p) : ink.text;
        if (n.shape != kShapeText) d->shape(std::move(outline), fill, stroke, sw, dash);
        else if (!n.style.fill.none()) d->shape(std::move(outline), fill);
        if (n.shape == kShapeTable) {
            table(n, lay, x, y, tc, stroke, sw, !n.style.fill.none() ? DiagramColour{} : p.tone(kMdBorder, dark ? 0.3f : 0.22f));
            continue;
        }
        RasterPath extra;
        if (diagram_shape_extra(n.shape, x, y, n.w, n.h, u, &extra)) d->shape(std::move(extra), {}, stroke, sw);
        const DiagramVec mid = diagram_shape_middle(n.shape, x, y, n.w, n.h, u);
        text_block(n.lines, mid.x, mid.y, tc, n.style.bold);
    }

    // Edges' labels, on a pill each.
    for (const LabelAt& l : labels) {
        const Edge& e = *l.e;
        RasterPath pill;
        const float lx = l.at.x - e.label_w / 2, ly = l.at.y - e.label_h / 2;
        pill.rect(lx, ly, e.label_w, e.label_h, std::min(e.label_h / 2, 6 * u));
        Style es = g.link_default;
        es.over(e.style);
        d->shape(std::move(pill), ink.label_fill);
        text_block(e.label, l.at.x, l.at.y, !es.text.none() ? es.text : ink.text, false);
        if (geo) {
            const int from = e.reversed ? e.b : e.a, to = e.reversed ? e.a : e.b;
            auto name = [&](int ref) { return is_cluster(ref) ? g.clusters[static_cast<size_t>(cluster_of(ref))].id : g.nodes[static_cast<size_t>(ref)].id; };
            geo->boxes.push_back({"label", name(e.from == e.to ? e.from : from) + "->" + name(e.from == e.to ? e.to : to), lx, ly, e.label_w, e.label_h});
        }
    }
}

bool lay_out(Graph g, const DiagramStyle& style, Drawing* out, DiagramGeometry* geo, std::string* err, bool compact = false) {
    resolve_styles(g);
    Laid laid;
    laid.g = std::move(g);
    if (!put_in_place(&laid, style, compact, err)) return false;
    const Layout lay(laid.g, style, *style.font, compact);  // (its sizes)
    draw(laid.g, lay, laid.lines, style, laid.w, laid.h, out, geo);
    if (style.stop.stop_requested()) {
        *err = "stopped";
        return false;
    }
    return true;
}

}  // namespace

bool flowchart_layout(const std::vector<std::string>& st, bool state, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    if (!style.font) {
        *err = "no font";
        return false;
    }
    Graph g;
    if (!(state ? parse_state(st, g, err) : parse_flowchart(st, g, err))) return false;
    if (g.nodes.empty() && g.clusters.empty()) {
        *err = "nothing in it";
        return false;
    }
    DiagramGeometry across_geo;
    if (!lay_out(g, style, out, geo ? &across_geo : nullptr, err)) return false;
    // Too wide across for the room: down instead, if that is less too wide;
    // still too wide, closer together, if that is (it is made smaller to
    // fit, and its text was too small to read).
    auto fits = [&](const Drawing& d) { return std::min(1.0f, style.room / std::max(1.0f, d.w)); };
    char dir = g.dir;
    if (out->w > style.room && (g.dir == 'R' || g.dir == 'L')) {
        Graph down = g;
        down.dir = 'D';
        Drawing d2;
        DiagramGeometry g2;
        std::string why;
        if (lay_out(down, style, &d2, geo ? &g2 : nullptr, &why) && fits(d2) > fits(*out) * 1.25f) {
            *out = std::move(d2);
            across_geo = std::move(g2);
            dir = 'D';
        }
    }
    if (out->w > style.room) {
        Graph close = g;
        close.dir = dir;
        Drawing d2;
        DiagramGeometry g2;
        std::string why;
        if (lay_out(close, style, &d2, geo ? &g2 : nullptr, &why, true) && fits(d2) > fits(*out) * 1.1f) {
            *out = std::move(d2);
            across_geo = std::move(g2);
        }
    }
    if (geo) *geo = std::move(across_geo);
    return true;
}

bool diagram_layered(LayeredGraph* lg, const DiagramStyle& style, std::string* err) {
    Laid laid;
    Graph& g = laid.g;
    g.dir = lg->dir, g.sep = lg->sep, g.layered = true;
    for (const LayeredGraph::Node& ln : lg->nodes) {
        Node n;
        n.id = ln.id;
        n.lines.clear();
        n.shape = ln.shape;
        n.fixed = true;
        n.w = ln.w, n.h = ln.h;
        n.cluster = ln.cluster;
        n.note_of = ln.note_of, n.note_left = ln.note_left;
        n.end_room = ln.end_room;
        g.nodes.push_back(std::move(n));
    }
    for (const LayeredGraph::Cluster& lc : lg->clusters) {
        Cluster c;
        c.id = lc.id;
        c.title = lc.title;
        c.parent = lc.parent;
        g.clusters.push_back(std::move(c));
    }
    for (const LayeredGraph::Edge& le : lg->edges) {
        Edge e;
        e.from = le.from, e.to = le.to;
        e.label = le.label;
        e.minlen = std::max(1, le.minlen);
        e.end_reach = le.end_reach, e.end_half = le.end_half, e.end_word = le.end_word;
        g.edges.push_back(std::move(e));
    }
    // (As a flowchart's: its work bounded, and given up when asked to stop.)
    if (!put_in_place(&laid, style, false, err)) return false;
    const Layout lay(g, style, *style.font, false);  // (its sizes)
    const std::vector<Route>& lines = laid.lines;
    lg->w = laid.w, lg->h = laid.h;
    for (size_t k = 0; k < g.nodes.size(); ++k) lg->nodes[k].x = g.nodes[k].x, lg->nodes[k].y = g.nodes[k].y;
    for (size_t k = 0; k < g.clusters.size(); ++k) {
        const Cluster& c = g.clusters[k];
        LayeredGraph::Cluster& lc = lg->clusters[k];
        lc.x = c.x, lc.y = c.y, lc.w = c.w, lc.h = c.h;
        lc.title_x = c.title_x >= 0 ? c.x + c.title_x : c.x + c.w / 2;
    }
    const std::map<int, std::vector<LayeredLoop>> loops = layered_loops(g, lay.font, lay.size, lay.line, lay.u, -2);
    std::map<int, size_t> loops_done;
    for (size_t k = 0; k < g.edges.size(); ++k) {
        const Edge& e = g.edges[k];
        LayeredGraph::Edge& le = lg->edges[k];
        le.label = e.label;
        if (!e.laid) continue;
        const DiagramVec axis = axis_of(e.dir);
        if (e.from == e.to) {
            float lw = 0;
            for (const std::string& l : e.label) lw = std::max(lw, lay.font.width(l, lay.size));
            const LayeredLoop& lp = loops.at(e.from)[loops_done[e.from]++];
            le.loop = true;
            le.pts = {lp.s, lp.a, lp.c1, lp.c2, lp.b, lp.t};
            le.out = lp.out;
            le.axis = axis;
            if (!e.label.empty()) le.label_at = lp.label, le.label_w = lw + 12 * lay.u, le.label_h = static_cast<float>(e.label.size()) * lay.line + 6 * lay.u;
            continue;
        }
        le.pts = lines[k].pts;
        if (e.reversed) std::reverse(le.pts.begin(), le.pts.end());
        le.axis = e.reversed ? DiagramVec{-axis.x, -axis.y} : axis;
        if (!e.label.empty() && e.label_w > 0) le.label_at = e.label_at, le.label_w = e.label_w, le.label_h = e.label_h;
    }
    return true;
}

}  // namespace blit

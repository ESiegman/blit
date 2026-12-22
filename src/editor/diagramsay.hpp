#pragma once
// What the readers of other diagram languages (diagramlang.hpp) share: a
// Mermaid source written statement by statement, each with the line it is
// from; words as Mermaid labels; what is not drawn, by its lines; and a
// flowchart kept as nodes, subgraphs and edges until all are known.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "diagramlang.hpp"

namespace blit {

struct SayLine {
    u32 no = 0;  // (1 the first)
    std::string text;
};

std::string_view say_trim(std::string_view s);
std::string say_lower(std::string_view s);
std::vector<SayLine> say_lines(std::string_view source);
bool say_starts(std::string_view s, std::string_view word);  // starts with the word, in any case, and it ends there
// s from its first word on (the word in `word`, lower case).
std::string_view say_word(std::string_view s, std::string* word);
// The parts of s between commas (or another `by`), outside quotes and
// brackets, each trimmed.
std::vector<std::string> say_split(std::string_view s, char by = ',');
std::string say_unquoted(std::string_view s);

// Words as a Mermaid label reads them back: "quoted", or bare (after a
// message's colon). \n in it ends a line.
std::string say_quoted(std::string_view s);
std::string say_bare(std::string_view s);

class SaySource {
public:
    explicit SaySource(std::string first) : text_(std::move(first) + "\n") { lines_.push_back(1); }
    // (a line end left in it, by a quote never closed, would be a statement's end)
    void add(std::string statement, u32 line) {
        for (char& c : statement) c = c == '\n' ? ' ' : c;
        text_ += "    " + statement + "\n", lines_.push_back(line);
    }
    // What blit leaves out, `what` at a line (said once, with all its lines).
    void left_out(u32 line, const std::string& what);
    void take_left_out(const SaySource& o) { out_ = o.out_; }
    void node(std::string id, std::string about, u32 line) { nodes_.push_back({std::move(id), std::move(about), line}); }
    std::string title;
    std::string name;
    DiagramSaid done();

private:
    std::string text_;
    std::vector<u32> lines_;
    std::vector<std::pair<std::string, std::vector<u32>>> out_;
    std::vector<DiagramSaidNode> nodes_;
};

DiagramSaid say_failed(u32 line, const std::string& why);

// A flowchart: nodes and subgraphs by id, edges between them.
class SayFlow {
public:
    struct Node {
        std::string key, label, shape = "rect", css, about;
        int group = -1;
        int beside = -1;  // (a note: the node it is beside,
        int beside_group = -1;  // or the subgraph)
        bool left = false;
        u32 line = 0;
    };
    struct Group {
        std::string key, label, css, dir;
        int parent = -1;
        u32 line = 0;
    };
    // An end: a node (from 0), or a subgraph (group g is -(g + 1)).
    struct Edge {
        int from = 0, to = 0;
        std::string label, word_from, word_to;
        std::string head_from = "none", head_to = "arrow";  // (as linkStyle's arrow-start names them)
        char line = '-';     // - solid, . dotted, = thick, ~ hidden
        std::string css;
        bool up = false;     // laid out the other way: `to` before `from`
        u32 at = 0;
    };
    static int of_group(int g) { return -(g + 1); }

    int find(const std::string& key) const;        // a node, or -1
    int find_group(const std::string& key) const;  // a subgraph, or -1
    int node(const std::string& key, u32 line);    // (made, if there is none: its label its key)
    int group(const std::string& key, const std::string& label, int parent, u32 line);
    void edge(Edge e) { edges.push_back(std::move(e)); }

    // The subgraphs with nothing in them made nodes, each of the shape
    // `shape` names for it.
    void boxed(const std::function<std::string(int group)>& shape);

    std::vector<Node> nodes;
    std::vector<Group> groups;
    std::vector<Edge> edges;
    std::string dir = "TD";
    // Written out: its nodes as n0, n1..., its subgraphs as g0, g1...
    void write(SaySource* out) const;

private:
    std::map<std::string, int> ids_, group_ids_;
};

}  // namespace blit

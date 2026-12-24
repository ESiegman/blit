#pragma once
// Graphviz's DOT (a CMake --graphviz dependency graph, LLVM's -dot-cfg, a
// project's own .dot or .gv): its nodes, edges, labels, shapes, clusters
// and direction, said again as a Mermaid flowchart, so that the Markdown
// preview's diagrams (diagram.hpp) draw it. What DOT has and a flowchart
// has not (colours, ranks, ports, HTML tables) is left out; an HTML
// label's text is kept.
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// A node of the graph: the flowchart calls the Kth of them nK. Its DOT id,
// its label (else none), and the line it is first named on (1 the first).
struct DotNode {
    std::string id, label;
    unsigned line = 0;
};

// A graph as it is written: its nodes and edges with every attribute, its
// subgraphs, and the order it says them in (a subgraph's items between its
// kOpen and its kClose, each node it names one of them).
struct DotGraph {
    struct Node {
        std::string id;
        std::map<std::string, std::string> attrs;  // (its own, and those its node [...] gives)
        unsigned line = 0;
        int cluster = -1;  // the subgraph it is first named in, or -1
        const std::string& attr(const std::string& key) const;  // ("": none)
    };
    struct Edge {
        size_t from = 0, to = 0;
        std::map<std::string, std::string> attrs;
        bool arrow = true;  // (->, else --)
        unsigned line = 0;
    };
    struct Cluster {
        std::string id, label;
        int parent = -1;
        unsigned line = 0;
    };
    struct Item {
        enum Kind : unsigned char { kNode, kEdge, kOpen, kClose } kind = kNode;
        size_t index = 0;
    };
    std::string name, label, direction = "TD";
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<Cluster> clusters;
    std::vector<Item> items;
};
bool dot_read(std::string_view dot, DotGraph* out, std::string* why);

// The flowchart's source (from "flowchart TD"); empty, with why, where the
// text is no graph. `nodes`, if given: the graph's nodes, in order.
std::string dot_to_mermaid(std::string_view dot, std::string* why, std::vector<DotNode>* nodes = nullptr);

}  // namespace blit

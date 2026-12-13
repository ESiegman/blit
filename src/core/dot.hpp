#pragma once
// Graphviz's DOT (a CMake --graphviz dependency graph, LLVM's -dot-cfg, a
// project's own .dot or .gv): its nodes, edges, labels, shapes, clusters
// and direction, said again as a Mermaid flowchart, so that the Markdown
// preview's diagrams (diagram.hpp) draw it. What DOT has and a flowchart
// has not (colours, ranks, ports, HTML tables) is left out; an HTML
// label's text is kept.
#include <string>
#include <string_view>

namespace blit {

// The flowchart's source (from "flowchart TD"); empty, with why, where the
// text is no graph.
std::string dot_to_mermaid(std::string_view dot, std::string* why);

}  // namespace blit

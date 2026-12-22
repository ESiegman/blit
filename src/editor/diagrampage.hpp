#pragma once
// A feature's diagrams, as a diagram tab shows them (appdiagramview.cpp):
// each a Mermaid source that blit lays out and paints itself
// (diagramtab.hpp), in a tab of its own, with no Markdown page between.
// A heading above the diagram (and a part's legend, its colours); what is known
// of its nodes (said when one is chosen, its source gone to, or another
// of the page's diagrams gone into); and what is not a diagram (a table
// of blocks, an address map) as Markdown, opened beside it on a key.
// Plain data: any feature's logic may make one.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// Lines of an open tab (from 1, to the last of them).
struct DiagramPlace {
    u64 tab = 0;
    u32 from = 0, to = 0;
};

struct DiagramNode {
    size_t diagram = 0;  // which of the page's diagrams it is in
    std::string id;      // its id in that diagram's Mermaid source
    std::string about;   // what the tab's bottom row says of it, chosen
    std::string file;    // its source (Enter goes there), or none
    u32 line = 0;        // (1 the first)
    int into = -1;       // a diagram of the page Enter goes into (Backspace back out), or -1; s then goes to its source
    std::vector<DiagramPlace> lines{};  // its lines in open tabs: lit and brought into view as it is chosen; Enter goes to the first, s to its source
};

struct DiagramPart {
    std::string name;    // (above it, where a page has more than one)
    std::string source;  // Mermaid's; empty: not drawn, `why` said in its place
    std::string why;
    std::string about;   // (under its name: what is its own, such as its clocks' colours)
    int up = -1;         // the diagram it is a part of (Backspace goes there, if it was not gone into from one)
};

struct DiagramPage {
    std::string title;  // the tab's
    std::string heading;
    std::vector<DiagramPart> diagrams;  // the first shown first
    std::vector<DiagramNode> nodes;
    int chosen = -1;      // the node chosen as it opens, on its diagram
    std::string details;  // Markdown: what is not a diagram, opened beside it on "t" (none: no key)
    std::vector<std::pair<std::string, std::string>> keys{};  // the feature's own keys, said in the bottom row ({"a", "add"})
};

// A file whose preview is a diagram tab following it (Graphviz's .dot and
// .gv, a Vivado block design's .bd, a memory map's .memmap and a linker
// script's .ld and .lds), not the Markdown preview.
inline bool memmap_file(std::string_view path) { return path.ends_with(".memmap") || path.ends_with(".ld") || path.ends_with(".lds"); }
inline bool diagram_file(std::string_view path) { return path.ends_with(".dot") || path.ends_with(".gv") || path.ends_with(".bd") || memmap_file(path); }

}  // namespace blit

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
    // For a diagram that is stepped (a state machine's run): a numbered mark
    // on an arrow, by its two ends and which of the arrows between them it
    // is; and the tab's bottom row while no node is chosen, with keys that
    // are the feature's own, before the tab's.
    struct Badge {
        size_t diagram = 0;
        std::string from, to;
        size_t nth = 0;
        std::string text;
    };
    std::vector<Badge> badges;
    std::string said;
    std::vector<std::pair<std::string, std::string>> keys;
    int chosen = -1;      // the node chosen as it opens, on its diagram
    std::string details;  // Markdown: what is not a diagram, opened beside it on "t" (none: no key)
};

// A file that is one diagram's own source, as it is drawn: Mermaid's .mmd
// and .mermaid, a WaveDrom timing diagram's .wavedrom and .wavejson.
inline bool diagram_source_file(std::string_view path) {
    for (const std::string_view e : {".mmd", ".mermaid", ".wavedrom", ".wavejson"})
        if (path.ends_with(e)) return true;
    return false;
}

// A memory map: its own .memmap, or a linker script's .ld and .lds.
inline bool memmap_file(std::string_view path) { return path.ends_with(".memmap") || path.ends_with(".ld") || path.ends_with(".lds"); }

// A file whose preview is a diagram tab following it (those, Graphviz's
// .dot and .gv, a Vivado block design's .bd, a memory map), not the Markdown preview.
inline bool diagram_file(std::string_view path) { return diagram_source_file(path) || path.ends_with(".dot") || path.ends_with(".gv") || path.ends_with(".bd") || memmap_file(path); }

}  // namespace blit

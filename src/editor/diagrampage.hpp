#pragma once
// A feature's diagrams, as a diagram tab shows them (appdiagramview.cpp):
// each a Mermaid source that blit lays out and paints itself
// (diagramtab.hpp), in a tab of its own, with no Markdown page between.
// A heading above the diagram (and a part's legend, its colours); what is known
// of its nodes (said when one is chosen, its source gone to, or another
// of the page's diagrams gone into); and what is not a diagram (a table
// of blocks, an address map) as Markdown, opened beside it on a key.
// Plain data: any feature's logic may make one.
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// Lines of an open tab (from 1, to the last of them); or in a trace's
// tab, a span of it, or in a graphics capture's, an event (`span` too).
struct DiagramPlace {
    u64 tab = 0;
    u32 from = 0, to = 0;
    i64 span = -1;
};

// Lines of a file, open or not (a model's block: the code generated from it).
struct DiagramCode {
    std::string file;
    u32 from = 0, to = 0;  // (1 the first)
    std::string said;      // its first line, where there are several to choose between
};

struct DiagramNode {
    size_t diagram = 0;  // which of the page's diagrams it is in
    std::string id;      // its id in that diagram's Mermaid source
    std::string about;   // what the tab's bottom row says of it, chosen
    std::string file;    // its source (Enter goes there), or none
    u32 line = 0;        // (1 the first)
    int into = -1;       // a diagram of the page Enter goes into (Backspace back out), or -1; s then goes to its source
    std::vector<DiagramPlace> lines{};  // its lines in open tabs: lit and brought into view as it is chosen; Enter goes to the first, s to its source
    std::vector<std::pair<std::string, std::string>> keys{};  // the tab's bottom row's while it is chosen, on a page of own_keys
    std::vector<DiagramCode> code{};  // its lines in files: lit where a split shows the file; Enter (s, where Enter goes elsewhere) goes there, or asks which
};

// Lines plotted over one axis, for a diagram that is numbers.
struct DiagramPlot {
    struct Line {
        std::string name;
        std::vector<double> x, y;
        bool step = false;  // held from each point to the next
    };
    struct Rule {
        double at = 0;
        std::string name;
        bool upright = false;  // at an x, else at a y
    };
    std::string title, x, y;
    std::vector<Line> lines;
    std::vector<Rule> rules;
};

struct DiagramPart {
    std::string name;    // (above it, where a page has more than one)
    std::string source;  // Mermaid's; empty: not drawn, `why` said in its place
    std::string why;
    std::string about;   // (under its name: what is its own, such as its clocks' colours)
    int up = -1;         // the diagram it is a part of (Backspace goes there, if it was not gone into from one)
    std::vector<u32> lines{};  // the file's line each of its statements is from (diagramlang.hpp), or none
    std::shared_ptr<const std::vector<DiagramPlot>> plots{};  // drawn one under the other, in place of a source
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
    bool own_keys = false;  // (those are all of them: a canvas's, appsyscanvas.cpp)
    bool waiting = false;  // (being worked out: what comes in its place is shown from its top left, as one just opened)
    int chosen = -1;      // the node chosen as it opens, on its diagram
    std::string details;  // Markdown: what is not a diagram, opened beside it on "t" (none: no key)
};

}  // namespace blit

#pragma once
// A diagram tab's picture (appdiagramview.cpp shows it): one of a page's
// diagrams (diagrampage.hpp) laid out by the diagrams' own layout
// (diagram.hpp) with its heading and its line on what it shows above it,
// the chosen node lit, as one drawing; and where its nodes were put, for
// choosing one with the keys or the mouse.
#include <string>
#include <string_view>
#include <vector>

#include "diagram.hpp"
#include "diagrampage.hpp"

namespace blit {

// A node of the page (its index in DiagramPage::nodes) where it was put,
// in the drawing's points.
struct DiagramPlaced {
    int node = -1;
    float x = 0, y = 0, w = 0, h = 0;
};

// The page's diagram `part` drawn, `chosen` (a node of the page, or -1)
// lit; its nodes' places in `placed` (reading order: top to bottom, then
// left to right). A diagram that cannot be drawn: its heading and why, in
// its place (false, and why in `err`). `geo`: the diagram's own layout, as
// diagram_make gives it (for the tests).
bool diagram_tab_draw(const DiagramPage& page, size_t part, int chosen, const DiagramStyle& st, Drawing* out, std::vector<DiagramPlaced>* placed, std::string* err,
                      DiagramGeometry* geo = nullptr);

// A flowchart's or state diagram's source with one more line: node `id`
// filled and outlined in these colours (#rrggbb). Others (a sequence
// diagram has no style lines) as they are.
std::string diagram_lit(std::string_view source, const std::string& id, const std::string& fill, const std::string& stroke);

// A picture painted clear around what is drawn put over the palette's
// background (a picture tab would show a checkerboard through it).
void diagram_opaque(RasterImage& img, const DiagramPalette& pal);

// "#rrggbb".
std::string diagram_hex(DiagramColour c);

// The node after (by 1) or before (by -1) `chosen` in reading order (the
// first, or the last, if none is chosen); -1 if there are none.
int diagram_tab_step(const std::vector<DiagramPlaced>& placed, int chosen, int by);
// The node at a point of the drawing (points), or -1.
int diagram_tab_at(const std::vector<DiagramPlaced>& placed, float x, float y);

// A page's tables (DiagramPage::details, Markdown) as the text of a view
// tab: headings, paragraphs and lists as they read; each table's columns
// padded to line up under a rule. Its colour runs: from off[i] on, style[i]
// (0 the text's, 3 the accent: headings and a table's header, 4 quieter:
// the rule). Each line's first link (its address, else none): Enter on the
// line goes there.
struct DiagramText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<std::string> links;
};
DiagramText diagram_tables(std::string_view markdown);

}  // namespace blit

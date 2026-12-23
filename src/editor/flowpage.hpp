#pragma once
// Boxes and the lines between them as a diagram tab's page
// (diagrampage.hpp), left to right, for a graph of any size: more boxes
// than read well on one diagram are put away by their groups ("rtl/uart"),
// each group a box that opens on a diagram of its own, where what its boxes
// are joined to elsewhere stands beside them, dashed. Knows nothing of what
// the boxes are (srcgraph.hpp and constraints.hpp make them).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

constexpr size_t kFlowMost = 30;  // boxes of its own on one diagram

struct FlowBox {
    enum Look : u8 { kPlain, kRound, kFile } look = kPlain;
    enum Mark : u8 { kNone, kBad, kWarn } mark = kNone;  // outlined in red, in amber
    std::string name, what;  // its words; a second line, quieter in meaning
    std::string group;       // where it is put away: a path ("rtl/uart")
    DiagramNode node;        // what is said of it, where it goes (its id and diagram are set here)
};
struct FlowLine {
    size_t from = 0, to = 0;  // boxes
    std::string label;
    bool dotted = false, bad = false;
};

// The boxes put on diagrams after the page's own, the first of them the
// whole; `chosen` (a box, or -1) chosen, on its diagram. `many`: what
// several are called ("files"). The first diagram's number.
size_t flow_page(DiagramPage* page, const std::string& name, const std::vector<FlowBox>& boxes, const std::vector<FlowLine>& lines, int chosen, const std::string& many);

// Words as a box's label, or as a table's cell, may hold them; cut to so many letters.
std::string flow_label(std::string_view s);
std::string flow_cell(std::string_view s);
std::string flow_cut(std::string_view s, size_t most);
// "[top.v:12](/p/top.v#L12)": a table's link to a place.
std::string flow_link(const std::string& shown, const std::string& file, u32 line);
// "1 file", "3 files".
std::string flow_count(size_t n, std::string_view one, std::string_view many);

}  // namespace blit

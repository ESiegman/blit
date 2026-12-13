#pragma once
// rocprof-compute's memory chart (report block 3), drawn from its layout:
// the JSON layout file of the GPU's family that `analyze` stores in the
// analysis database (workload.memory_chart_layout_extdata; the format is
// rocprof-compute's src/memory_chart/README.md). Blocks on a grid of
// columns, stacked in a column by their order, one above the grid and one
// below it at most, blocks inside blocks; each block's metrics, a bar under
// a percentage; arrows between neighbouring columns (or up and down to the
// blocks above and below), each with its metric. Drawn with the diagram
// primitives (diagram.hpp) at the size given, made smaller to fit.
#include <string>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

struct DiagramStyle;
struct Drawing;

struct MemMetric {
    std::string metric_id, title, category;
    bool bar = false;
};

struct MemBlock {
    std::string id, title, style, parent;
    int column = 0, row = 0, order = 0;
    std::vector<MemMetric> content;
    std::vector<u32> children;  // (in their order)
};

struct MemArrow {
    std::string from, to, direction, group;  // direction: "forward", "backward", "both"
    MemMetric m;
    bool stacked = false;
};

struct MemLayout {
    std::string description, scope_a, scope_b, split;
    std::vector<MemBlock> blocks;
    std::vector<MemArrow> arrows;
    // What may be chosen, in the chart's order: a block's metric (block,
    // its place in content) or an arrow (arrow, -1).
    struct Item {
        u32 at = 0;
        i32 metric = -1;
        bool arrow() const { return metric < 0; }
    };
    std::vector<Item> items;
    const MemMetric& item_metric(const Item& i) const { return i.arrow() ? arrows[i.at].m : blocks[i.at].content[static_cast<size_t>(i.metric)]; }
    std::string item_name(const Item& i) const;  // ("L2 Hit", "VL1D to L2 Read BW")
};

// The layout from its JSON. False with *why when it is not one this reader knows.
bool memchart_parse(std::string json, MemLayout* out, std::string* why);

// A metric as the chart shows it: its value with its unit, and how full its bar is (0 to 1).
struct MemValue {
    std::string text;
    double frac = -1;  // (below 0: no bar)
};

// The chart laid out at most `room` points wide (smaller to fit), item
// `chosen` lit (-1: none); each item's box (points) in *hits.
struct MemBox {
    float x = 0, y = 0, w = 0, h = 0;
};
bool memchart_draw(const MemLayout& l, const std::unordered_map<std::string, MemValue>& values, i32 chosen, const DiagramStyle& style, float room, Drawing* out,
                   std::vector<MemBox>* hits, std::string* why);

}  // namespace blit

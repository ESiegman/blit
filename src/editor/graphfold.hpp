#pragma once
// A graph of any size as a page of flowcharts that can each be read: one of
// more than kFoldMost boxes is split into groups, each on a diagram of its
// own; the first diagram has a box for each group, and groups of groups
// where there are that many. What leads out of a diagram ends at a dashed
// box that stands for the group it goes to. Which boxes go together is the
// caller's to say: a compiler's blocks by which dominates which
// (irgraph.hpp), a GPU's graph by when its nodes can run (gpugraph.hpp).
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

constexpr size_t kFoldMost = 30;  // boxes on one diagram, besides those that stand for its neighbours

struct FoldItem {
    std::string name, what;  // the two lines of its box
    DiagramNode node;        // (what is said of it, and its lines)
    const char* open = "[\"";   // its shape, as Mermaid writes it around the words
    const char* close = "\"]";
    std::string css;         // a class of FoldGraph::classes, or "away" (dashed)
    int frame = -1;          // the frame drawn around it, or -1
};

struct FoldWay {
    u32 to = 0;
    std::string when;
    char line = '-';  // - plain, = thick, . dotted
};

struct FoldFrame {
    std::string name;
    int parent = -1;
};

// The boxes as they stand, or the groups of them one step further out.
struct FoldLevel {
    std::vector<std::vector<FoldWay>> ways;
    std::vector<u32> up;                  // each one's parent, where the graph has a tree
    std::vector<std::vector<u32>> holds;  // the graph's own boxes in each
};

struct FoldGraph {
    std::vector<FoldItem> items;
    std::vector<std::vector<FoldWay>> ways;
    std::vector<u32> up;    // a tree of them (its own number: a root), or none
    std::vector<u32> rank;  // each one's place: a group is called after its first
    std::vector<FoldFrame> frames;
    // Of a level of more than kFoldMost: each box's group, numbered from 0.
    std::function<std::vector<u32>(const FoldLevel&)> groups;
    const char* direction = "TD";
    const char* one = "block";
    const char* many = "blocks";
    std::string classes;  // (Mermaid's classDef lines)
};

// The graph drawn: its first diagram at `top` of the page (there already, its
// name and what is said of it kept), the groups' after the last. `chosen`:
// the box chosen as it opens (~0: none).
void fold_draw(const FoldGraph& g, u32 chosen, DiagramPage* page, size_t top);

// Where each box's ways go.
std::vector<std::vector<u32>> fold_edges(const std::vector<std::vector<FoldWay>>& ways);

// "1 block", "3 blocks".
std::string fold_counted(size_t n, const char* one, const char* many);
// UTF-8 text no longer than `most` characters.
std::string fold_cut(std::string_view s, size_t most);
// In a Mermaid label: what it would read as its own, by its number.
std::string fold_label(std::string_view s);

}  // namespace blit

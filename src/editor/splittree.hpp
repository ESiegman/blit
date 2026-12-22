#pragma once
// How a window is split, and how much room each split gets: the tree of
// splits (SplitNode), a split's size locked (SplitLock), and the sizes
// worked out from both (SplitRoom): placing the splits, a divider moved,
// every split made the same size. Nothing here knows what a split shows.
#include <memory>

#include "common.hpp"
#include "compat.hpp"

namespace blit {

struct Pane;  // (a split, as the window has it: a token here)

// How the window is split: a leaf shows a pane, anything else is two
// halves, side by side or one above the other, each split further or not.
struct SplitNode {
    Pane* pane = nullptr;
    bool side_by_side = true;
    float share = 0.5f;  // of the first half
    std::unique_ptr<SplitNode> a, b;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // where it was last placed
};

// A split's size kept: its width, its height or both, in cells of the
// window's text (so that a change of the text's size keeps as much of the
// text in view). 0: not locked.
struct SplitLock {
    float cols = 0, rows = 0;
    bool any() const { return cols > 0 || rows > 0; }
    bool operator==(const SplitLock&) const = default;
};

// The sizes of a tree's splits. `across` is along x: a width, or a share of
// two halves side by side.
class SplitRoom {
public:
    using LockOf = SplitLock& (*)(Pane&);
    // A cell of the window's text; the least a split gets while there is
    // room (pixels); each split's lock.
    SplitRoom(int cell_w, int cell_h, int least_w, int least_h, LockOf lock_of) : cell_w_(cell_w), cell_h_(cell_h), least_w_(least_w), least_h_(least_h), lock_(lock_of) {}

    // Every node given its rectangle. A half whose size is locked has it as
    // far as the room allows, and the other half the rest; the node's share
    // then follows, so that a lock let go changes nothing on show.
    void place(SplitNode& n, int x0, int y0, int x1, int y1) const;

    // A node's division moved to this share by hand (its divider dragged, a
    // split made wider): what is locked on either side is locked at its new
    // size.
    void divide(SplitNode& n, float share) const;

    // The splits of each row and column made the same size, those locked
    // left as they are; and so is a division `keep` says to leave.
    void even(SplitNode& root, function_ref<bool(const SplitNode&)> keep) const;

    // Whether a lock says where a node's division is (its share follows).
    bool governed(const SplitNode& n) const { return !n.pane && (fixed(*n.a, n.side_by_side) >= 0 || fixed(*n.b, n.side_by_side) >= 0); }

private:
    int cell(bool across) const { return across ? cell_w_ : cell_h_; }
    float& lock(const SplitNode& leaf, bool across) const;
    int fixed(const SplitNode& n, bool across) const;    // the size it is locked at, pixels (-1: it takes what there is)
    bool holds(const SplitNode& n, bool across) const;   // something locked in it that way
    int least(const SplitNode& n, bool across) const;    // what it needs for what is locked in it to have its size
    void fix(SplitNode& n, bool across, int size) const;  // what makes it fixed locked at this size in all
    struct Weight {
        float locked = 0, free = 0;  // pixels locked in it, and how many splits share the rest
    };
    Weight weight(const SplitNode& n, bool across) const;
    void even(SplitNode& n, float w, float h, function_ref<bool(const SplitNode&)> keep) const;

    int cell_w_, cell_h_, least_w_, least_h_;
    LockOf lock_;
};

// The node whose leaf shows a pane (null: none), and the one it is a half of.
SplitNode* split_leaf(SplitNode* n, const Pane* p, SplitNode** parent = nullptr);

// Whether the split of a leaf is divided from another that way, by any
// node above it (so that a width, or a height, of its own means anything).
bool split_divided(const SplitNode* root, const Pane* p, bool across);

}  // namespace blit

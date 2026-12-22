#pragma once
// Layout undo and redo: a window's arrangement as it was at each change of
// it (the splits, their sizes, which tabs are in which), and what going back
// to one comes to (LayoutPlan). Opening a file, closing one of several tabs
// or bringing one to the front is not a change of the arrangement: those
// only bring the last picture up to date. Nothing here touches a window:
// applayout.cpp takes the pictures and carries out the plans.
#include <string>
#include <vector>

#include "common.hpp"
#include "compat.hpp"
#include "splittree.hpp"

namespace blit {

// A window's arrangement, taken at one moment.
struct LayoutShot {
    struct Tab {
        u64 doc = 0;
        std::string path;    // its file, whole ("": none that could be opened again)
        bool blank = false;  // a new file with nothing in it: goes with its split
    };
    struct Split {
        u64 id = 0;
        std::vector<Tab> tabs;
        u64 front = 0;  // the tab in front, by its document
        int zoom = 0;   // its own text size
        SplitLock lock;
        bool holds(u64 doc) const;
    };
    // The tree: a leaf is a split (its place in `splits`), anything else two
    // halves. The first is the root; there is none in an empty one.
    struct Node {
        int split = -1;
        bool side_by_side = true;
        float share = 0.5f;
        bool governed = false;  // a lock says where the division is: the share only follows
        int a = -1, b = -1;
    };
    std::vector<Node> nodes;
    std::vector<Split> splits;
    u64 focused = 0;  // the split with the keyboard (0: none of these)
    u64 dock = 0;     // the terminals' split, if it is on show here

    const Split* split(u64 id) const;
    // Without that split: its other half has its room.
    LayoutShot without(u64 id) const;
    // With that split along the bottom, under all the others, `share` of the
    // room above it. A tab another split has here stays there, and with no
    // others nothing is added (a terminal is in one split at a time).
    LayoutShot with_below(const Split& s, float share) const;
};

// Whether two pictures show the same arrangement: the same splits, divided
// alike, no tab moved from one to another. The terminals' split shown or
// hidden between them is no difference. `sizes`: whether the splits' sizes
// (their shares and locks) count.
bool layout_same(const LayoutShot& a, const LayoutShot& b, bool sizes = true);

// What to do to have a window as a picture has it.
struct LayoutPlan {
    struct Item {
        u64 doc = 0;       // a tab open now
        std::string open;  // or a file closed since, to be opened again
    };
    struct Split {
        u64 id = 0;
        std::vector<Item> items;
        size_t front = 0;
        int zoom = 0;
        SplitLock lock;
    };
    std::vector<LayoutShot::Node> nodes;  // (as LayoutShot's; a leaf's split is its place in `splits`)
    std::vector<Split> splits;            // each with a tab at least; none: nothing of the picture is left
    u64 focused = 0;
};

// The way from `now` to `want`. Every tab open now stays open: one the
// picture does not have stays in its split, or goes to the one that gets
// the keyboard when its split goes (but a blank new file, which goes with
// it). A split that comes back shows its files again, those closed since
// too, where `exists` says there is still one; a split that never went is
// not given back what was closed in it. `elsewhere`: the tabs open in the
// other windows, which come back from there.
LayoutPlan layout_plan(const LayoutShot& want, const LayoutShot& now, const std::vector<LayoutShot::Tab>& elsewhere, function_ref<bool(const std::string&)> exists);

// One window's steps, the last hundred.
class LayoutHistory {
public:
    static constexpr size_t kMost = 100;

    // The arrangement as it is now: a step, if it differs from the one
    // before. `run`: not 0 for one of a run of small changes (a split made
    // wider by a key, again and again), which are one step together.
    void note(LayoutShot now, u64 run = 0);
    // The arrangement to go back to (or forward to), taken off its list;
    // `now` goes on the other one. False: there is none.
    bool undo(LayoutShot now, LayoutShot* to) { return step(undo_, redo_, std::move(now), to); }
    bool redo(LayoutShot now, LayoutShot* to) { return step(redo_, undo_, std::move(now), to); }
    // What came of it: the arrangement now, no step of its own.
    void settle(LayoutShot now);
    void clear();
    size_t undos() const { return undo_.size(); }
    size_t redos() const { return redo_.size(); }

private:
    bool step(std::vector<LayoutShot>& from, std::vector<LayoutShot>& to, LayoutShot now, LayoutShot* out);

    std::vector<LayoutShot> undo_, redo_;
    LayoutShot last_;
    bool known_ = false;
    u64 run_ = 0;
};

}  // namespace blit

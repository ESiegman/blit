// The sizes of a window's splits (splittree.hpp).
#include "splittree.hpp"

#include <algorithm>
#include <cmath>

namespace blit {

SplitNode* split_leaf(SplitNode* n, const Pane* p, SplitNode** parent) {
    if (!n) return nullptr;
    if (n->pane) return n->pane == p ? n : nullptr;
    for (SplitNode* half : {n->a.get(), n->b.get()}) {
        if (!half) continue;
        if (half->pane == p) {
            if (parent) *parent = n;
            return half;
        }
        if (SplitNode* hit = split_leaf(half, p, parent)) return hit;
    }
    return nullptr;
}

bool split_divided(const SplitNode* root, const Pane* p, bool across) {
    if (!root || root->pane) return false;
    for (const SplitNode* half : {root->a.get(), root->b.get()}) {
        if (!split_leaf(const_cast<SplitNode*>(half), p)) continue;
        return root->side_by_side == across || split_divided(half, p, across);
    }
    return false;
}

float& SplitRoom::lock(const SplitNode& leaf, bool across) const {
    SplitLock& l = lock_(*leaf.pane);
    return across ? l.cols : l.rows;
}

// Two halves along the way asked about are locked together only if both are
// (else the one that is not takes what is left); one above the other, a
// column is as wide as whichever of them is locked.
int SplitRoom::fixed(const SplitNode& n, bool across) const {
    if (n.pane) {
        const float cells = lock(n, across);
        return cells > 0 ? static_cast<int>(std::lround(cells * static_cast<float>(cell(across)))) : -1;
    }
    const int a = fixed(*n.a, across), b = fixed(*n.b, across);
    if (n.side_by_side != across) return std::max(a, b);
    return a >= 0 && b >= 0 ? a + b : -1;
}

bool SplitRoom::holds(const SplitNode& n, bool across) const {
    if (n.pane) return lock(n, across) > 0;
    return holds(*n.a, across) || holds(*n.b, across);
}

int SplitRoom::least(const SplitNode& n, bool across) const {
    if (n.pane) {
        const int f = fixed(n, across);
        return f >= 0 ? f : across ? least_w_ : least_h_;
    }
    const int a = least(*n.a, across), b = least(*n.b, across);
    return n.side_by_side == across ? a + b : std::max(a, b);
}

void SplitRoom::place(SplitNode& n, int x0, int y0, int x1, int y1) const {
    n.x0 = x0, n.y0 = y0, n.x1 = x1, n.y1 = y1;
    if (n.pane) return;
    const bool across = n.side_by_side;
    const int from = across ? x0 : y0, size = across ? x1 - x0 : y1 - y0;
    // Neither half gets less than a few cells, while there is room for that.
    const int some = std::min(across ? least_w_ : least_h_, size / 2);
    const int fa = fixed(*n.a, across), fb = fixed(*n.b, across);
    int want = static_cast<int>(std::lround(static_cast<float>(size) * n.share));
    if (fa >= 0 && fb >= 0) want = static_cast<int>(std::lround(static_cast<double>(size) * fa / std::max(1, fa + fb)));  // (both: what is over, or short, by their sizes)
    else if (fa >= 0) want = fa;
    else if (fb >= 0) want = size - fb;
    const int la = holds(*n.a, across) ? least(*n.a, across) : some, lb = holds(*n.b, across) ? least(*n.b, across) : some;
    int at = 0;
    if (fa >= 0 && fb >= 0) at = std::clamp(want, some, size - some);
    else if (la + lb <= size) at = std::clamp(want, la, size - lb);
    else at = std::clamp(fa >= 0 ? size - some : fb >= 0 ? some : static_cast<int>(static_cast<double>(size) * la / (la + lb)), some, size - some);  // (no room for all of it: as much as there is)
    if ((fa >= 0 || fb >= 0) && at == want && size > 0) n.share = static_cast<float>(at) / static_cast<float>(size);
    if (across) {
        place(*n.a, x0, y0, from + at, y1);
        place(*n.b, from + at, y0, x1, y1);
    } else {
        place(*n.a, x0, y0, x1, from + at);
        place(*n.b, x0, from + at, x1, y1);
    }
}

void SplitRoom::fix(SplitNode& n, bool across, int size) const {
    if (n.pane) {
        if (float& l = lock(n, across); l > 0) l = static_cast<float>(std::max(1, size)) / static_cast<float>(cell(across));
        return;
    }
    const int a = fixed(*n.a, across), b = fixed(*n.b, across);
    if (n.side_by_side != across) {
        if (a >= 0) fix(*n.a, across, size);
        if (b >= 0) fix(*n.b, across, size);
        return;
    }
    if (a < 0 || b < 0) return;
    const int first = static_cast<int>(std::lround(static_cast<double>(size) * a / std::max(1, a + b)));
    fix(*n.a, across, first);
    fix(*n.b, across, size - first);
}

void SplitRoom::divide(SplitNode& n, float share) const {
    if (n.pane) return;
    n.share = share;
    const bool across = n.side_by_side;
    const int size = across ? n.x1 - n.x0 : n.y1 - n.y0;
    if (size <= 0) return;
    const int some = std::min(across ? least_w_ : least_h_, size / 2);
    const int at = std::clamp(static_cast<int>(std::lround(static_cast<float>(size) * share)), some, size - some);
    if (fixed(*n.a, across) >= 0) fix(*n.a, across, at);
    if (fixed(*n.b, across) >= 0) fix(*n.b, across, size - at);
}

SplitRoom::Weight SplitRoom::weight(const SplitNode& n, bool across) const {
    if (const int f = fixed(n, across); f >= 0) return {static_cast<float>(f), 0};
    if (n.pane) return {0, 1};
    const Weight a = weight(*n.a, across), b = weight(*n.b, across);
    if (n.side_by_side == across) return {a.locked + b.locked, a.free + b.free};
    return {std::max(a.locked, b.locked), std::max(a.free, b.free)};
}

void SplitRoom::even(SplitNode& n, float w, float h, function_ref<bool(const SplitNode&)> keep) const {
    if (n.pane) return;
    const bool across = n.side_by_side;
    const float size = across ? w : h;
    if (!keep(n)) {
        const Weight a = weight(*n.a, across), b = weight(*n.b, across);
        const float free = a.free + b.free;
        if (a.locked <= 0 && b.locked <= 0) {
            n.share = std::clamp(a.free / free, 0.1f, 0.9f);
        } else if (free > 0 && size > 0) {
            const float each = std::max(0.0f, size - a.locked - b.locked) / free;
            n.share = std::clamp((a.locked + a.free * each) / size, 0.02f, 0.98f);
        }
    }
    const float first = size * n.share;
    even(*n.a, across ? first : w, across ? h : first, keep);
    even(*n.b, across ? size - first : w, across ? h : size - first, keep);
}

void SplitRoom::even(SplitNode& root, function_ref<bool(const SplitNode&)> keep) const {
    even(root, static_cast<float>(root.x1 - root.x0), static_cast<float>(root.y1 - root.y0), keep);
}

}  // namespace blit

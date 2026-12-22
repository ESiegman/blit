// Layout undo and redo (layouthistory.hpp).
#include "layouthistory.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace blit {

bool LayoutShot::Split::holds(u64 doc) const {
    return std::ranges::any_of(tabs, [doc](const Tab& t) { return t.doc == doc; });
}

const LayoutShot::Split* LayoutShot::split(u64 id) const {
    for (const Split& s : splits)
        if (s.id == id) return &s;
    return nullptr;
}

namespace {

// A tree copied without the leaves `gone` names, into `out`: its root there
// (-1: nothing left of it).
int prune(const std::vector<LayoutShot::Node>& from, int at, function_ref<bool(int split)> gone, std::vector<LayoutShot::Node>& out) {
    if (at < 0 || at >= static_cast<int>(from.size())) return -1;
    const LayoutShot::Node n = from[static_cast<size_t>(at)];
    if (n.split >= 0) {
        if (gone(n.split)) return -1;
        out.push_back(n);
        return static_cast<int>(out.size()) - 1;
    }
    const size_t here = out.size();
    out.push_back(n);
    const int a = prune(from, n.a, gone, out);
    const int b = prune(from, n.b, gone, out);
    if (a >= 0 && b >= 0) {
        out[here].a = a, out[here].b = b;
        return static_cast<int>(here);
    }
    // (One half left, or none: it takes this node's place.)
    const int left = a >= 0 ? a : b;
    out.erase(out.begin() + static_cast<std::ptrdiff_t>(here));
    for (size_t i = here; i < out.size(); ++i) {
        if (out[i].a > static_cast<int>(here)) --out[i].a;
        if (out[i].b > static_cast<int>(here)) --out[i].b;
    }
    return left < 0 ? -1 : left - 1;
}

bool same_tree(const LayoutShot& x, int i, const LayoutShot& y, int j, bool sizes) {
    if (i < 0 || j < 0) return i < 0 && j < 0;
    const LayoutShot::Node &a = x.nodes[static_cast<size_t>(i)], &b = y.nodes[static_cast<size_t>(j)];
    if ((a.split >= 0) != (b.split >= 0)) return false;
    if (a.split >= 0) {
        const LayoutShot::Split &s = x.splits[static_cast<size_t>(a.split)], &t = y.splits[static_cast<size_t>(b.split)];
        return s.id == t.id && (!sizes || s.lock == t.lock);
    }
    if (a.side_by_side != b.side_by_side) return false;
    if (sizes && !(a.governed && b.governed) && std::fabs(a.share - b.share) > 0.001f) return false;
    return same_tree(x, a.a, y, b.a, sizes) && same_tree(x, a.b, y, b.b, sizes);
}

// Whether a tab left one split for another between the two.
bool moved(const LayoutShot& a, const LayoutShot& b) {
    for (const LayoutShot::Split& s : a.splits)
        for (const LayoutShot::Tab& t : s.tabs) {
            const LayoutShot::Split* same = b.split(s.id);
            if (same && same->holds(t.doc)) continue;
            for (const LayoutShot::Split& o : b.splits)
                if (o.holds(t.doc) && !(a.split(o.id) && a.split(o.id)->holds(t.doc))) return true;
        }
    return false;
}

// A split made anew in the place of one that went, with a tab of its (a
// perspective put in place makes them all anew): the same one, in b's words.
// `there` says whether a split is in either picture, their terminals' too.
void same_places(const LayoutShot& a, int i, LayoutShot& b, int j, function_ref<bool(u64, u64)> there) {
    if (i < 0 || j < 0) return;
    const LayoutShot::Node &x = a.nodes[static_cast<size_t>(i)], &y = b.nodes[static_cast<size_t>(j)];
    if (x.split < 0 && y.split < 0) return same_places(a, x.a, b, y.a, there), same_places(a, x.b, b, y.b, there);
    if (x.split < 0 || y.split < 0) return;
    const LayoutShot::Split& s = a.splits[static_cast<size_t>(x.split)];
    LayoutShot::Split& t = b.splits[static_cast<size_t>(y.split)];
    if (s.id == t.id || there(s.id, t.id)) return;
    if (std::ranges::any_of(s.tabs, [&](const LayoutShot::Tab& d) { return t.holds(d.doc); })) t.id = s.id;
}

}  // namespace

LayoutShot LayoutShot::without(u64 id) const {
    LayoutShot out = *this;
    out.nodes.clear();
    prune(nodes, nodes.empty() ? -1 : 0, [&](int s) { return splits[static_cast<size_t>(s)].id == id; }, out.nodes);
    // (The split itself stays in the list, in no leaf: the others' places are as they were.)
    for (Split& s : out.splits)
        if (s.id == id) s.id = 0, s.tabs.clear();
    if (out.focused == id) out.focused = 0;
    if (out.dock == id) out.dock = 0;
    return out;
}

LayoutShot LayoutShot::with_below(const Split& s, float share) const {
    LayoutShot out = *this;
    if (split(s.id)) return out.dock = s.id, out;
    Split rest = s;
    std::erase_if(rest.tabs, [&](const Tab& t) { return std::ranges::any_of(splits, [&](const Split& o) { return o.holds(t.doc); }); });
    if (rest.tabs.empty()) return out;
    if (!rest.holds(rest.front)) rest.front = rest.tabs.back().doc;
    out.splits.push_back(std::move(rest));
    out.dock = s.id;
    Node leaf;
    leaf.split = static_cast<int>(out.splits.size()) - 1;
    if (nodes.empty()) {
        out.nodes = {leaf};
        return out;
    }
    Node root;
    root.side_by_side = false;
    root.share = share;
    root.a = 1;
    root.b = static_cast<int>(nodes.size()) + 1;
    out.nodes.assign(1, root);
    for (Node n : nodes) {
        if (n.split < 0) ++n.a, ++n.b;
        out.nodes.push_back(n);
    }
    out.nodes.push_back(leaf);
    return out;
}

bool layout_same(const LayoutShot& a, const LayoutShot& b, bool sizes) {
    const LayoutShot x = a.dock && !b.dock ? a.without(a.dock) : a;
    LayoutShot y = b.dock && !a.dock ? b.without(b.dock) : b;
    const int i = x.nodes.empty() ? -1 : 0, j = y.nodes.empty() ? -1 : 0;
    same_places(x, i, y, j, [&](u64 of_a, u64 of_b) { return a.split(of_b) || b.split(of_a); });
    return same_tree(x, i, y, j, sizes) && !moved(x, y);
}

LayoutPlan layout_plan(const LayoutShot& want, const LayoutShot& now, const std::vector<LayoutShot::Tab>& elsewhere, function_ref<bool(const std::string&)> exists) {
    using Tab = LayoutShot::Tab;
    using Split = LayoutShot::Split;
    // The tab open now that a picture's is: itself, or its file opened again since (0: none).
    auto open_now = [&](const Tab& t) -> u64 {
        u64 same_file = 0;
        auto look = [&](const Tab& o) {
            if (!t.path.empty() && o.path == t.path && !same_file) same_file = o.doc;
            return o.doc == t.doc;
        };
        for (const Split& s : now.splits)
            for (const Tab& o : s.tabs)
                if (look(o)) return o.doc;
        for (const Tab& o : elsewhere)
            if (look(o)) return o.doc;
        return same_file;
    };
    auto has = [](const LayoutPlan::Split& s, u64 doc) { return std::ranges::any_of(s.items, [doc](const LayoutPlan::Item& i) { return i.doc == doc; }); };

    LayoutPlan plan;
    std::vector<int> leaf_of;  // (each of the picture's splits: whether a leaf shows it)
    leaf_of.assign(want.splits.size(), 0);
    for (const LayoutShot::Node& n : want.nodes)
        if (n.split >= 0) leaf_of[static_cast<size_t>(n.split)] = 1;
    for (const Split& s : want.splits) {
        LayoutPlan::Split& p = plan.splits.emplace_back();
        p.id = s.id, p.zoom = s.zoom, p.lock = s.lock;
        if (!leaf_of[static_cast<size_t>(&s - want.splits.data())]) continue;
        const Split* still = now.split(s.id);
        if (still) p.zoom = still->zoom;  // (its text's size is not the arrangement's)
        for (const Tab& t : s.tabs) {
            if (const u64 doc = open_now(t)) {
                if (!has(p, doc)) p.items.push_back({doc, {}});
            } else if (!still && !t.path.empty() && exists(t.path)) {
                p.items.push_back({0, t.path});
            }
        }
        if (!p.items.empty()) continue;
        // Nothing of it is open: a split has a tab at least, the one it had in front if there is still a file.
        const Tab* back = nullptr;
        for (const Tab& t : s.tabs)
            if (!t.path.empty() && exists(t.path) && (!back || t.doc == s.front)) back = &t;
        if (back) p.items.push_back({0, back->path});
    }
    // The split the keyboard goes to: the picture's, when the splits differ;
    // else (a divider moved, a tab) it stays where it is.
    auto alive = [&](u64 id) {
        for (size_t i = 0; i < plan.splits.size(); ++i)
            if (id && plan.splits[i].id == id && leaf_of[i] && !plan.splits[i].items.empty()) return true;
        return false;
    };
    bool same_splits = true;
    for (size_t i = 0; i < want.splits.size(); ++i) same_splits = same_splits && (!leaf_of[i] || now.split(want.splits[i].id));
    for (const Split& s : now.splits) same_splits = same_splits && alive(s.id);
    plan.focused = same_splits && alive(now.focused) ? now.focused : alive(want.focused) ? want.focused : alive(now.focused) ? now.focused : 0;
    if (!plan.focused)
        for (const LayoutPlan::Split& s : plan.splits)
            if (!plan.focused && alive(s.id) && s.id != want.dock) plan.focused = s.id;
    if (!plan.focused)
        for (const LayoutPlan::Split& s : plan.splits)
            if (!plan.focused && alive(s.id)) plan.focused = s.id;
    if (!plan.focused) return {};  // (nothing of it is left)

    // Every tab open now that has no place yet.
    auto planned = [&](u64 id) -> LayoutPlan::Split* {
        for (LayoutPlan::Split& s : plan.splits)
            if (s.id == id && alive(id)) return &s;
        return nullptr;
    };
    u64 home = plan.focused;  // (not among the terminals)
    if (home == want.dock)
        for (const LayoutPlan::Split& s : plan.splits)
            if (s.id != want.dock && alive(s.id)) home = s.id;
    for (const Split& s : now.splits)
        for (const Tab& t : s.tabs) {
            LayoutPlan::Split* here = planned(s.id);
            if (here && has(*here, t.doc)) continue;
            const bool placed = std::ranges::any_of(plan.splits, [&](const LayoutPlan::Split& p) { return has(p, t.doc); });
            if (placed) {
                // It is where the picture has it. If it was there already, this is another view of it, opened since: that stays too.
                const bool also = here && std::ranges::any_of(now.splits, [&](const Split& o) {
                    const LayoutPlan::Split* p = o.id == s.id ? nullptr : planned(o.id);
                    return p && o.holds(t.doc) && has(*p, t.doc);
                });
                if (also) here->items.push_back({t.doc, {}});
                continue;
            }
            if (here) here->items.push_back({t.doc, {}});
            else if (!t.blank) planned(home)->items.push_back({t.doc, {}});
        }

    // Each split's tab in front: the one it has now, unless the one the
    // picture has there is coming back to it.
    for (size_t i = 0; i < want.splits.size(); ++i) {
        const Split& s = want.splits[i];
        LayoutPlan::Split& p = plan.splits[i];
        const Split* still = now.split(s.id);
        auto at = [&](u64 doc, const std::string& path) {
            for (size_t k = 0; k < p.items.size(); ++k)
                if (doc ? p.items[k].doc == doc : !path.empty() && p.items[k].open == path) return k;
            return p.items.size();
        };
        size_t front = p.items.size();
        for (const Tab& t : s.tabs) {
            if (t.doc != s.front) continue;
            const u64 doc = open_now(t);
            front = at(doc, t.path);
            if (still && doc && still->holds(doc)) front = p.items.size();  // (there all along)
        }
        if (front == p.items.size() && still) front = at(still->front, {});
        if (front == p.items.size() && still) {
            for (const Tab& t : s.tabs)
                if (t.doc == s.front) front = at(open_now(t), t.path);
        }
        p.front = front < p.items.size() ? front : 0;
    }

    prune(want.nodes, want.nodes.empty() ? -1 : 0, [&](int s) { return plan.splits[static_cast<size_t>(s)].items.empty(); }, plan.nodes);
    // (Those with nothing to show are in no leaf now, and go from the list too.)
    std::vector<int> to(plan.splits.size(), -1);
    std::vector<LayoutPlan::Split> kept;
    for (LayoutShot::Node& n : plan.nodes) {
        if (n.split < 0) continue;
        to[static_cast<size_t>(n.split)] = static_cast<int>(kept.size());
        kept.push_back(std::move(plan.splits[static_cast<size_t>(n.split)]));
        n.split = to[static_cast<size_t>(n.split)];
    }
    plan.splits = std::move(kept);
    return plan;
}

void LayoutHistory::note(LayoutShot now, u64 run) {
    if (!known_ || layout_same(last_, now)) return known_ = true, last_ = std::move(now), void();
    if (run && run == run_ && layout_same(last_, now, false)) return last_ = std::move(now), void();
    undo_.push_back(std::move(last_));
    if (undo_.size() > kMost) undo_.erase(undo_.begin());
    redo_.clear();
    run_ = run;
    last_ = std::move(now);
}

bool LayoutHistory::step(std::vector<LayoutShot>& from, std::vector<LayoutShot>& to, LayoutShot now, LayoutShot* out) {
    run_ = 0;
    if (from.empty()) return false;
    *out = std::move(from.back());
    from.pop_back();
    to.push_back(std::move(now));
    return true;
}

void LayoutHistory::settle(LayoutShot now) {
    known_ = true;
    run_ = 0;
    last_ = std::move(now);
}

void LayoutHistory::clear() {
    undo_.clear(), redo_.clear();
    known_ = false;
    run_ = 0;
    last_ = {};
}

}  // namespace blit

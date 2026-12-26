// The sizes of a window's splits (splittree.hpp): shares, locked sizes in a
// window made larger and smaller, dividers moved, every split the same size.
#include <cstdio>
#include <string>

#include "splittree.hpp"

namespace blit {
struct Pane {
    char name = 0;
    SplitLock lock;
};
}  // namespace blit

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static Pane A{'A', {}}, B{'B', {}}, C{'C', {}}, D{'D', {}};

static std::unique_ptr<SplitNode> leaf(Pane& p) {
    auto n = std::make_unique<SplitNode>();
    n->pane = &p;
    return n;
}

static std::unique_ptr<SplitNode> two(bool side_by_side, std::unique_ptr<SplitNode> a, std::unique_ptr<SplitNode> b, float share = 0.5f) {
    auto n = std::make_unique<SplitNode>();
    n->side_by_side = side_by_side, n->share = share;
    n->a = std::move(a), n->b = std::move(b);
    return n;
}

static SplitRoom room() {  // (cells of 10x20, at least 100 by 60 pixels)
    return SplitRoom(10, 20, 100, 60, [](Pane& p) -> SplitLock& { return p.lock; });
}

// Each split's width and height: "A 300x600 B 700x600".
static std::string sizes(const SplitNode& n) {
    if (n.pane) return std::string(1, n.pane->name) + " " + std::to_string(n.x1 - n.x0) + "x" + std::to_string(n.y1 - n.y0);
    return sizes(*n.a) + " " + sizes(*n.b);
}

static std::string placed(SplitNode& n, int w, int h) {
    room().place(n, 0, 0, w, h);
    return sizes(n);
}

static void fresh() { A.lock = B.lock = C.lock = D.lock = {}; }

int main() {
    const auto none = [](const SplitNode&) { return false; };
    fresh();
    {
        auto t = two(true, leaf(A), two(false, leaf(B), leaf(C), 0.25f), 0.3f);
        check("by their shares", placed(*t, 1000, 800), "A 300x800 B 700x200 C 700x600");
        t->share = 0.01f;
        check("never less than a few cells", placed(*t, 1000, 800), "A 100x800 B 900x200 C 900x600");
        check("but for a window with no room for that", placed(*t, 120, 800), "A 60x800 B 60x200 C 60x600");
        check("a width divided from another, a height too", std::string(split_divided(t.get(), &B, true) ? "yes " : "no ") + (split_divided(t.get(), &B, false) ? "yes " : "no ") + (split_divided(t.get(), &A, false) ? "yes" : "no"), "yes yes no");
        SplitNode* parent = nullptr;
        check("a leaf found, and what it is a half of", split_leaf(t.get(), &C, &parent) == t->b->b.get() && parent == t->b.get() ? "yes" : "no", "yes");
    }
    {
        // Locked wider than the window has room for, then let go: it stays where it was on show.
        auto t = two(true, leaf(A), leaf(B), 0.3f);
        A.lock.cols = 200;
        check("locked wider than there is room for", placed(*t, 1000, 600), "A 900x600 B 100x600");
        fresh();
        check("let go: nothing moves", placed(*t, 1000, 600), "A 900x600 B 100x600");
    }
    {
        auto t = two(true, leaf(A), leaf(B));
        placed(*t, 1000, 600);
        A.lock.cols = 50;
        check("locked where it is: nothing moves", placed(*t, 1000, 600), "A 500x600 B 500x600");
        check("a wider window: the other has the rest", placed(*t, 1400, 600), "A 500x600 B 900x600");
        check("a narrower one", placed(*t, 800, 600), "A 500x600 B 300x600");
        check("one with no room for it: as much as there is", placed(*t, 550, 600), "A 450x600 B 100x600");
        check("and its size again once there is", placed(*t, 1000, 600), "A 500x600 B 500x600");
        placed(*t, 2000, 600);
        A.lock = {};
        check("let go: it stays as it is on show", placed(*t, 2000, 600), "A 500x600 B 1500x600");
        B.lock.cols = 40;
        check("the second half locked", placed(*t, 1000, 600), "A 600x600 B 400x600");
        A.lock.cols = 40;
        check("both locked: what is over is shared by their sizes", placed(*t, 1000, 600), "A 500x600 B 500x600");
        A.lock = B.lock = {};
        A.lock.rows = 10;
        t->share = 0.5f;
        check("a height that nothing is divided from says nothing", placed(*t, 1000, 600), "A 500x600 B 500x600");
    }
    fresh();
    {
        // A | (B / C): B's width locked is the column's.
        auto t = two(true, leaf(A), two(false, leaf(B), leaf(C)));
        B.lock.cols = 30;
        check("a column is as wide as the split locked in it", placed(*t, 1000, 600), "A 700x600 B 300x300 C 300x300");
        fresh();
        // (A | B) | C with A locked: the inner pair has its share, A its size in it.
        auto u = two(true, two(true, leaf(A), leaf(B)), leaf(C), 0.6f);
        A.lock.cols = 20;
        check("one of a pair locked", placed(*u, 1000, 600), "A 200x600 B 400x600 C 400x600");
        u->share = 0.1f;
        check("the pair keeps room for it", placed(*u, 1000, 600), "A 200x600 B 100x600 C 700x600");
        check("locks say where the inner division is, not the outer", std::string(room().governed(*u) ? "yes " : "no ") + (room().governed(*u->a) ? "yes" : "no"), "no yes");
    }
    fresh();
    {
        auto t = two(true, leaf(A), leaf(B));
        A.lock.cols = 50;
        placed(*t, 1000, 600);
        room().divide(*t, 0.3f);
        check("the divider of a locked split moved: locked at its new size", placed(*t, 1000, 600), "A 300x600 B 700x600");
        check("which it keeps", placed(*t, 1500, 600), "A 300x600 B 1200x600");
        room().divide(*t, 0.0f);
        check("not to nothing", placed(*t, 1000, 600), "A 100x600 B 900x600");
        fresh();
        auto u = two(true, two(true, leaf(A), leaf(B)), leaf(C), 0.6f);
        A.lock.cols = 20, B.lock.cols = 40;
        placed(*u, 1000, 600);
        room().divide(*u, 0.3f);
        check("two locked side by side: both, by their sizes", placed(*u, 1000, 600), "A 100x600 B 200x600 C 700x600");
    }
    fresh();
    {
        auto t = two(true, leaf(A), two(true, leaf(B), two(false, leaf(C), leaf(D), 0.2f), 0.9f), 0.2f);
        placed(*t, 900, 600);
        room().even(*t, none);
        check("the same size", placed(*t, 900, 600), "A 300x600 B 300x600 C 300x300 D 300x300");
        A.lock.cols = 10;
        room().even(*t, none);
        check("the rest the same, the locked one as it is", placed(*t, 900, 600), "A 100x600 B 400x600 C 400x300 D 400x300");
        fresh();
        B.lock.cols = 50;
        room().even(*t, none);
        check("wherever the locked one is", placed(*t, 900, 600), "A 200x600 B 500x600 C 200x300 D 200x300");
        fresh();
        t->share = 0.25f, t->b->share = 0.8f;
        placed(*t, 1000, 600);
        room().even(*t, [&](const SplitNode& n) { return &n == t.get(); });
        check("a division to be left is left", placed(*t, 1000, 600), "A 250x600 B 375x600 C 375x300 D 375x300");
    }
    if (failed) std::printf("splittree: %d failed\n", failed);
    else std::printf("splittree: all passed\n");
    return failed != 0;
}

// Splits: the window divided into panes, side by side or one above the
// other, each with its own tabs. How they are arranged is a small tree
// (SplitNode); this file places the panes, moves the dividers, and carries
// tabs, whole groups of tabs and files from the tree from one pane to
// another, or to a new pane at the side of one.
#include <algorithm>
#include <cmath>
#include <cstring>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appbinary.hpp"
#include "appdebug.hpp"
#include "appemb.hpp"
#include "apptest.hpp"
#include "appcommands.hpp"
#include "appvim.hpp"
#include "applsp.hpp"
#include "appserial.hpp"
#include "appscpi.hpp"
#include "appremote.hpp"
#include "appbookmarks.hpp"
#include "appdired.hpp"
#include "apprefactor.hpp"
#include "appnotebook.hpp"
#include "appcellpins.hpp"
#include "appnoterun.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "paintnote.hpp"
#include "tabbar.hpp"
#include "textbox.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr float kEdgeZone = 0.28f;  // this share of a pane, in from each side, is "split here"
constexpr u32 kBlankCell = 0;

Pane* first_pane(SplitNode* n) {
    while (n && !n->pane) n = n->a.get();
    return n ? n->pane : nullptr;
}

// Puts a pane beside the one a leaf shows: the leaf becomes two halves.
void attach(SplitNode* leaf, Pane* fresh, bool side_by_side, bool first) {
    auto old_half = std::make_unique<SplitNode>();
    old_half->pane = leaf->pane;
    auto new_half = std::make_unique<SplitNode>();
    new_half->pane = fresh;
    leaf->pane = nullptr;
    leaf->side_by_side = side_by_side;
    leaf->share = 0.5f;
    leaf->a = std::move(first ? new_half : old_half);
    leaf->b = std::move(first ? old_half : new_half);
}

// Takes a pane out of the arrangement: what was its other half has the
// room of both. (Not for the last pane.)
void detach(SplitNode* root, const Pane* p) {
    SplitNode* parent = nullptr;
    SplitNode* leaf = split_leaf(root, p, &parent);
    if (!leaf || !parent) return;
    std::unique_ptr<SplitNode> rest = std::move(parent->a.get() == leaf ? parent->b : parent->a);
    std::unique_ptr<SplitNode> a = std::move(rest->a), b = std::move(rest->b);
    parent->pane = rest->pane;
    parent->side_by_side = rest->side_by_side;
    parent->share = rest->share;
    parent->a = std::move(a);  // (lets go of the leaf)
    parent->b = std::move(b);
}

// The node whose divider is under a point, if any.
SplitNode* divider_at(SplitNode* n, int px, int py, int grab) {
    if (!n || n->pane) return nullptr;
    const bool inside = px >= n->x0 && px < n->x1 && py >= n->y0 && py < n->y1;
    if (inside && (n->side_by_side ? std::abs(px - n->b->x0) <= grab : std::abs(py - n->b->y0) <= grab)) return n;
    if (SplitNode* hit = divider_at(n->a.get(), px, py, grab)) return hit;
    return divider_at(n->b.get(), px, py, grab);
}

std::string_view file_name(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

}  // namespace

struct App::Drag {
    DragKind kind = kDragNone;
    bool moving = false;  // the mouse has gone far enough for this to be a drag and not a click
    bool away = false;    // it has left where it was picked up (its own tab bar, the side panel)
    float press_x = 0, press_y = 0, x = 0, y = 0;  // window coordinates
    u64 doc = 0;               // a tab: the document
    u64 pane = 0;              // a tab or a group: the pane it came from
    std::string path;          // a file from the tree
    SplitNode* node = nullptr; // a divider: whose
    // Where it would land if let go now: in a pane (among its tabs), or
    // as a new split along one edge of it. 0: nowhere.
    u64 over = 0;
    Edge edge = kEdgeNone;
    bool on_bar = false;
    size_t bar_index = 0;
    bool outside = false;  // a tab or a group carried out of the window: let go, it gets a window of its own
    // What is carried along under the mouse.
    TextBox ghost;
    std::string label;
    u32 ghost_font = ~0u;
    // The mouse pointer over a divider.
    SDL_Cursor* across = nullptr;
    SDL_Cursor* updown = nullptr;
    int cursor = 0;  // 0 the usual one, 1 across, 2 up and down
};

// ---------------------------------------------------------------- arrangement

void App::splits_create() { drag_ = std::make_shared<Drag>(); }

void App::for_each_pane(function_ref<void()> fn) {
    Pane* const focused = pane_;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc) continue;
        pane_ = p.get();
        fn();
    }
    pane_ = focused;
}

// Gives every pane its rectangle: the window right of the side panel,
// divided the way the tree says.
void App::place_panes(int w, int h) {
    if (!tree_on() || !font_) return;
    SplitNode& root = *tree_on();
    split_sizes().place(root, std::min(chrome_left(), w), toolbar_px(), std::max(std::min(chrome_left(), w) + 1, w - right_px()), std::max(toolbar_px() + 1, h - vim_px() - status_px() - serial_mon().dock_px()));  // (the bottom lines are the command line's and the status bar's; above them, the serial picker when it is docked)
    // (One split maximized: it has all of it, and the others are put far off
    // to the left at the size they had, so that nothing in them is laid out
    // or drawn anew for it.)
    const Pane* const all = maximized_in(win_on_);
    auto put = [&](auto&& self, const SplitNode& n) -> void {
        if (!n.pane) return self(self, *n.a), self(self, *n.b);
        const SplitNode& r = n.pane == all ? root : n;
        const int off = all && n.pane != all ? 1 << 20 : 0;
        n.pane->x0 = r.x0 - off, n.pane->x1 = r.x1 - off;
        n.pane->y0 = r.y0, n.pane->y1 = r.y1;
    };
    put(put, root);
    for_each_pane([this] {  // (never past the pane's own edges, however little room it has)
        pane_->text_y = std::min(pane_->y0 + tabs_px() + crumbs_px(*pane_), pane_->y1);
        pane_->text_x = std::min(pane_->x0 + gutter_px(), pane_->x1);
    });
}

Pane* App::pane_at(int px, int py) const {
    for (auto p = panes_.rbegin(); p != panes_.rend(); ++p)  // (from the last: a peek's box, over the split it floats on)
        if (px >= (*p)->x0 && px < (*p)->x1 && py >= (*p)->y0 && py < (*p)->y1) return p->get();
    return nullptr;
}

Pane* App::split_at(int px, int py) const {
    for (const std::unique_ptr<Pane>& p : panes_)
        if (!p->floating && px >= p->x0 && px < p->x1 && py >= p->y0 && py < p->y1) return p.get();
    return nullptr;
}

// Gives a pane the keyboard. The language server goes with it, to the file
// in front there.
void App::focus_pane(Pane* p) {
    if (!p) return;
    if (keys_) {  // (pane_ only stood in for the split with the keyboard, in another window: that one gives it up)
        pane_ = keys_;
        keys_ = nullptr;
    }
    p->focused_ns = now_ns();
    if (p == pane_) return;
    if (const Pane* all = p->floating ? nullptr : maximized_in(p->win); all && all != p) maximize_off(p->win);  // (one behind it: on show again)
    lsp().stop_lsp(true);
    // The same file in both: Vim leaves the view it was in (Insert mode
    // ends there, at that view's cursor) and takes up the other's.
    if (cfg_.modal && pane_ && pane_->doc && p->doc == pane_->doc && modal().attached() == pane_->doc->id) {
        place_view(pane_);
        vim_->suspend(pane_->doc->ed);
        pane_->doc->ed.watch = nullptr;
        modal().detach();
    }
    pane_ = p;
    place_view(pane_);
    dragging_ = dragging_thumb_ = false;
    lsp_pending_ = true;
    grammars_pending_ = true;
    dirty_ = true;
    if (pane_->doc) vim_attach();
}

void App::forget_doc(Doc* d) {
    watch_closed_ = true;
    layout_doc_gone(*d);  // (where it was, for a split brought back with it)
    undo_keep(*d);  // (its undo history kept for its file, if it is saved)
    watch_there(d);  // (one on another machine no longer watched there)
    remote().forget(d->id);  // (a save of it to another machine under way: it takes its own copy of the text)
    if (lsp().followed() == d) lsp().stop_lsp();
    lsp().lsp_forget(*d);  // (its language server lets go of its text)
    if (script_) script_closed(*d);  // (BufDelete, at the next tick)
    minimap_forget(*d);  // (its minimap's pictures let go of)
    wrap_forget(*d);     // (and the soft wrap maps made for it)
    if (d->nb) notebooks().forget(*d);  // (a notebook's kernel ends)
    note_run().forget(d->id);           // (a note's end)
    cell_pins().forget(*d);             // (its pins stay, in blit's folder)
    build_forget(d->id);  // (a run of a task's: no longer the Build tab's)
    bookmarks().doc_closed(*d);  // (its bookmarks as its file has them)
    modal().doc_closed(*d);   // (its marks kept by its file)
    scpi().closed(d->id);   // (an instrument let go of)
    dired().forget(*d);     // (a folder's tab: its lines no longer kept)
    refactors().forget(*d); // (a preview put aside: whoever waits for it told)
    testing().doc_closed(d->id);   // (its tests' lines)
    debug().doc_closed(*d);        // (a paused program's value: the file written for it)
    embedded().doc_closed(d->id);  // (its CubeMX blocks)
    binary().forget(d->id);        // (the file its inspector read)
    if (!d->made_file.empty()) {  // (the file made for it alone goes with it)
        if (!is_remote(d->made_file)) fs_forget_made(d->made_file);
        else (void)remote().errand([path = d->made_file](std::stop_token) -> std::function<void()> { return fs_forget_made(path), nullptr; });
    }
    for (const std::unique_ptr<Pane>& p : panes_) p->places.erase(d->id);
}

Pane* App::split_pane(Pane* target, Edge edge) {
    if (!target || edge == kEdgeNone || panes_.size() >= kMaxViews) return nullptr;
    SplitNode* leaf = split_leaf(tree_of(target).get(), target);
    if (!leaf) return nullptr;
    if (drag_->kind == kDragDivider) drag_->kind = kDragNone;  // the tree is about to change under it
    // A locked split divided the way it is locked: its two halves have its
    // room between them, so it is locked at half.
    const bool across = edge == kEdgeLeft || edge == kEdgeRight;
    if (float& size = across ? target->lock.cols : target->lock.rows; size > 0 && split_divided(tree_of(target).get(), target, across)) size /= 2;
    Pane* fresh = add_pane();
    fresh->win = target->win;
    attach(leaf, fresh, edge == kEdgeLeft || edge == kEdgeRight, edge == kEdgeLeft || edge == kEdgeTop);
    place_panes(px_w_, px_h_);
    dirty_ = true;
    return fresh;
}

void App::split_share(Pane* p, float first) {
    SplitNode* parent = nullptr;
    if (!split_leaf(tree_of(p).get(), p, &parent) || !parent) return;
    parent->share = std::clamp(first, 0.1f, 0.9f);
    place_panes(px_w_, px_h_);
    dirty_ = true;
}

void App::pane_beside(Pane* p, Pane* target, Edge edge) {
    if (!p || !target || p == target || edge == kEdgeNone || p->floating || target->floating) return;  // (a box is in no arrangement)
    if (drag_->kind == kDragDivider) drag_->kind = kDragNone;  // the tree is about to change under it
    lsp().stop_lsp(true);
    lsp_pending_ = true;
    if (!tree_of(p) || tree_of(p)->pane == p) return;  // (a window's only split stays where it is)
    detach(tree_of(p).get(), p);
    p->win = target->win;
    attach(split_leaf(tree_of(target).get(), target), p, edge == kEdgeLeft || edge == kEdgeRight, edge == kEdgeLeft || edge == kEdgeTop);
    place_panes(px_w_, px_h_);
    dirty_ = true;
}

// Ctrl-W o and :only: the other splits go (not the terminals'), their
// tabs joining the ones beside them until this split has them all.
void App::split_only() {
    Pane* const keep = pane_;
    if (keep->floating || keep == dock_pane()) return;
    for (size_t tries = panes_.size(); tries-- > 0;) {
        Pane* other = nullptr;
        for (const std::unique_ptr<Pane>& q : panes_)
            if (q.get() != keep && q.get() != dock_pane() && !q->floating) other = q.get();
        if (!other) break;
        focus_pane(other);
        split_close();
    }
    for (const std::unique_ptr<Pane>& q : panes_)
        if (q.get() == keep) focus_pane(keep);
    dirty_ = true;
}

// Cmd+Shift+W: the split with the keyboard goes. Its tabs join the split
// beside it (the one that takes its room), in their order after that
// split's own, the one that was in front staying in front; a new file
// with nothing in it goes with the split. The terminals' split is hidden
// instead (its programs keep running). The last split cannot go: its tabs
// close, each with unsaved changes asked about as Cmd+W asks.
void App::split_close() {
    Pane* const p = pane_;
    if (p->floating) return p == drawer_pane() ? drawer_close() : peek_close();
    if (p == dock_pane()) return dock_hide();
    if (p->win && tree_of(p) && tree_of(p)->pane == p) {  // another window's only split: the window closes, its tabs to the first
        windows_closing_.push_back(p->win);
        return;
    }
    auto blank = [](const Doc& d) { return d.ed.path.empty() && !d.ed.modified() && d.ed.buf.size() == 0 && d.has_own_text() && d.title.empty(); };
    // Another split its tabs could go to: one of this window's, not a box
    // over them (the drawer, a definition peeked at) nor the terminals'.
    const auto another = [&](const std::unique_ptr<Pane>& q) { return q.get() != p && q.get() != dock_pane() && !q->floating && q->win == p->win; };
    const bool last = std::ranges::none_of(panes_, another);
    if (last) {  // (beside the terminals' split, if that is on show, there is no other)
        for (size_t i = p->docs.size(); i-- > 0;) {
            if (blank(*p->docs[i])) continue;
            if (!tab_close(i)) return;  // (the user said no: the rest stay)
        }
        return;
    }
    SplitNode* parent = nullptr;
    SplitNode* leaf = split_leaf(tree_of(p).get(), p, &parent);
    if (!leaf || !parent) return;
    Pane* heir = first_pane(parent->a.get() == leaf ? parent->b.get() : parent->a.get());
    if (heir && heir == dock_pane())  // (not into the terminals)
        for (const std::unique_ptr<Pane>& q : panes_)
            if (another(q)) heir = q.get();
    if (!heir || heir == p) return;
    const u64 front = p->doc ? p->doc->id : 0, heir_id = heir->id, heir_front = heir->doc ? heir->doc->id : 0;
    std::vector<u64> blanks;
    for (const std::shared_ptr<Doc>& d : p->docs)
        if (blank(*d)) blanks.push_back(d->id);
    for (size_t n = p->docs.size(); n > 0; --n) move_doc(p, 0, heir, heir->docs.size());  // (the last move lets go of p)
    for (const std::unique_ptr<Pane>& q : panes_) {
        if (q->id != heir_id) continue;
        focus_pane(q.get());
        for (const u64 id : blanks) {
            size_t i = 0;
            Pane* where = nullptr;
            if (pane_->docs.size() > 1 && find_doc(id, &where, &i) && where == pane_) tab_close(i, true);
        }
        // (Its front tab in front; if that was a new file that went, the one that was in front here.)
        const bool kept = std::ranges::any_of(pane_->docs, [&](const std::shared_ptr<Doc>& d) { return d->id == front; });
        for (size_t i = 0; i < pane_->docs.size(); ++i)
            if (pane_->docs[i]->id == (kept ? front : heir_front)) tab_show(i);
        break;
    }
    panel_focus(false);
    pick_theme();
    dirty_ = true;
}

void App::keys_back(Pane* was) {
    if (std::ranges::any_of(panes_, [was](const std::unique_ptr<Pane>& p) { return p.get() == was; })) pane_ = was;
}

void App::remove_pane(Pane* p) {
    const bool window_goes = p && p->win && tree_of(p) && tree_of(p)->pane == p;  // (another window's only split: the window goes with it)
    if (!p || last_split(p) || (panes_.size() < 2 && !window_goes)) return;
    if (drag_->kind == kDragDivider) drag_->kind = kDragNone;
    for (const std::shared_ptr<Doc>& d : p->docs) {
        if (views_of(d.get()) == 1) forget_doc(d.get());  // (one another split shows stays, with its place there)
        else if (d->placed == p->id) d->placed = 0;
    }
    if (window_goes) {
        tree_of(p).reset();  // (windows_tick lets go of the window)
        const u32 gone = p->win;
        const bool focused = p == pane_;
        std::erase_if(panes_, [p](const std::unique_ptr<Pane>& x) { return x.get() == p; });
        if (focused) {
            // The keyboard to the split that had it before (put aside, if
            // this was its window's event), else any.
            Pane* heir = keys_;
            keys_ = nullptr;
            auto better = [&](Pane* q) {
                if (q->doc && !q->floating && (!heir || q->focused_ns > heir->focused_ns)) heir = q;
            };
            if (!heir) {
                for (const std::unique_ptr<Pane>& q : panes_) better(q.get());
                if (scope_)
                    for (const auto& [i, q] : scope_->aside) better(q.get());
            }
            pane_ = heir;
            if (pane_) {
                place_view(pane_);
                lsp_pending_ = true;
                grammars_pending_ = true;
                if (pane_->doc) vim_attach();
            }
            dragging_ = dragging_thumb_ = false;
        }
        windows_closing_.push_back(gone);
        pick_theme();
        dirty_ = true;
        return;
    }
    // Its neighbour takes the room, and the keyboard if this pane had it.
    SplitNode* parent = nullptr;
    SplitNode* leaf = split_leaf(tree_of(p).get(), p, &parent);
    Pane* heir = leaf && parent ? first_pane(parent->a.get() == leaf ? parent->b.get() : parent->a.get()) : nullptr;
    if (p->floating) heir = host_of(p);  // (a box's: the split it was over)
    detach(tree_of(p).get(), p);
    const bool focused = p == pane_;
    std::erase_if(panes_, [p](const std::unique_ptr<Pane>& x) { return x.get() == p; });
    if (!heir || std::none_of(panes_.begin(), panes_.end(), [heir](const auto& x) { return x.get() == heir; })) heir = panes_.front().get();
    if (focused) {
        pane_ = heir;
        place_view(pane_);
        dragging_ = dragging_thumb_ = false;
        lsp_pending_ = true;
        grammars_pending_ = true;
    }
    place_panes(px_w_, px_h_);
    pick_theme();
    dirty_ = true;
}

// Takes a pane out of the arrangement as remove_pane does, but keeps it
// whole, its tabs and what runs in them, for put_pane to bring back.
// `room`: the share of the space it had with its other half.
std::unique_ptr<Pane> App::take_pane(Pane* p, float* room) {
    if (!p || last_split(p) || panes_.size() < 2) return nullptr;
    SplitNode* parent = nullptr;
    SplitNode* leaf = split_leaf(tree_of(p).get(), p, &parent);
    if (!leaf || !parent) return nullptr;
    if (drag_->kind == kDragDivider) drag_->kind = kDragNone;
    const bool first = parent->a.get() == leaf;
    if (room) *room = first ? parent->share : 1 - parent->share;
    Pane* heir = first_pane(first ? parent->b.get() : parent->a.get());
    detach(tree_of(p).get(), p);
    std::unique_ptr<Pane> out;
    for (std::unique_ptr<Pane>& x : panes_)
        if (x.get() == p) out = std::move(x);
    std::erase_if(panes_, [](const std::unique_ptr<Pane>& x) { return !x; });
    if (!heir || std::none_of(panes_.begin(), panes_.end(), [heir](const auto& x) { return x.get() == heir; })) heir = panes_.front().get();
    if (p == pane_) {
        pane_ = heir;
        place_view(pane_);
        dragging_ = dragging_thumb_ = false;
        lsp_pending_ = true;
        grammars_pending_ = true;
        if (pane_->doc) vim_attach();
    }
    place_panes(px_w_, px_h_);
    pick_theme();
    dirty_ = true;
    return out;
}

// Puts a pane take_pane kept back in, on that side of `target`, with
// `room` of the space they share. False: there is no room for another
// split (it stays out).
bool App::put_pane(std::unique_ptr<Pane>& p, Pane* target, Edge edge, float room) {
    if (!p || !target || edge == kEdgeNone || panes_.size() >= kMaxViews) return false;
    SplitNode* leaf = split_leaf(tree_of(target).get(), target);
    if (!leaf) return false;
    if (drag_->kind == kDragDivider) drag_->kind = kDragNone;
    Pane* raw = p.get();
    raw->win = target->win;
    panes_.push_back(std::move(p));
    attach(leaf, raw, edge == kEdgeLeft || edge == kEdgeRight, edge == kEdgeLeft || edge == kEdgeTop);
    raw->cache_rev = ~0ull;
    split_room(raw, room);
    pick_theme();
    return true;
}

Pane* App::pane_under_all(std::unique_ptr<Pane>* away) {
    if (!split_ || split_->pane || panes_.size() >= kMaxViews) return nullptr;
    if (drag_->kind == kDragDivider) drag_->kind = kDragNone;
    Pane* raw = nullptr;
    if (away && *away) {
        raw = away->get();
        panes_.push_back(std::move(*away));
    } else {
        raw = add_pane();
    }
    raw->win = 0;  // (the first window's bottom)
    auto old = std::make_unique<SplitNode>();
    old->side_by_side = split_->side_by_side;
    old->share = split_->share;
    old->a = std::move(split_->a);
    old->b = std::move(split_->b);
    auto fresh = std::make_unique<SplitNode>();
    fresh->pane = raw;
    split_->side_by_side = false;
    split_->share = 0.5f;
    split_->a = std::move(old);
    split_->b = std::move(fresh);
    raw->cache_rev = ~0ull;
    place_panes(px_w_, px_h_);
    pick_theme();
    dirty_ = true;
    return raw;
}

Pane* App::pane_right_of(std::unique_ptr<SplitNode>& node) {
    if (!node || node->pane || panes_.size() >= kMaxViews) return nullptr;
    if (drag_->kind == kDragDivider) drag_->kind = kDragNone;
    Pane* const raw = add_pane();
    raw->win = 0;
    auto old = std::make_unique<SplitNode>();
    old->side_by_side = node->side_by_side;
    old->share = node->share;
    old->a = std::move(node->a);
    old->b = std::move(node->b);
    auto fresh = std::make_unique<SplitNode>();
    fresh->pane = raw;
    node->side_by_side = true;
    node->share = 0.5f;
    node->a = std::move(old);
    node->b = std::move(fresh);
    raw->cache_rev = ~0ull;
    place_panes(px_w_, px_h_);
    dirty_ = true;
    return raw;
}

void App::split_room(Pane* p, float room) {
    SplitNode* parent = nullptr;
    SplitNode* leaf = split_leaf(tree_of(p).get(), p, &parent);
    if (!leaf || !parent) return;
    parent->share = std::clamp(parent->a.get() == leaf ? room : 1 - room, 0.1f, 0.9f);
    place_panes(px_w_, px_h_);
    for (const std::unique_ptr<Pane>& q : panes_) q->cache_rev = ~0ull;
    dirty_ = true;
}

// A tab behind another, put in front of the split beside it, or of the one
// along the bottom (dock): made, where there is none, or brought back. The
// keyboard stays where it is.
void App::tab_beside(u64 id, bool dock) {
    Pane* in = nullptr;
    size_t at = 0;
    if (!find_doc(id, &in, &at) && !dock_hidden()) return;
    Pane* into = dock ? dock_show(pane_) : nullptr;  // (hidden with the tab in it: that is all)
    if (!find_doc(id, &in, &at) || !in || in == into) return;
    if (!dock && (in->doc->id == id || in == dock_pane() || in->floating)) return;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (!into && p.get() != in && p.get() != dock_pane() && !p->floating && p->win == in->win) into = p.get();
    if (!into) into = split_pane(in, kEdgeRight);
    if (!into) return;
    Pane* const keep = pane_ == in && in->docs.size() == 1 ? into : pane_;  // (a split left with no tab goes)
    move_doc(in, at, into, into->docs.size());
    focus_pane(keep);
}

// Moves a tab from one pane to another (or to another place in its own),
// where it comes to the front. A pane left with no tabs goes.
void App::move_doc(Pane* from, size_t index, Pane* to, size_t at) {
    if (!from || !to || index >= from->docs.size()) return;
    lsp().stop_lsp(true);  // whichever file it was following may be about to move or step back
    lsp_pending_ = true;
    if (from != to) {
        const Doc* moving = from->docs[index].get();
        for (size_t k = 0; k < to->docs.size(); ++k)
            if (to->docs[k].get() == moving) {  // it shows there already: that tab comes to the front, this one goes
                Pane* const keep = pane_;
                pane_ = from;
                tab_close(index, true);
                const bool still = std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& q) { return q.get() == to; });
                if (still) {
                    pane_ = to;
                    for (size_t j = 0; j < to->docs.size(); ++j)
                        if (to->docs[j].get() == moving) tab_show(j);
                }
                const bool kept = std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& q) { return q.get() == keep; });
                pane_ = kept ? keep : (still ? to : panes_.front().get());
                place_view(pane_);
                pick_theme();
                dirty_ = true;
                return;
            }
        // (Its place goes with it.)
        if (const auto it = from->places.find(moving->id); it != from->places.end()) {
            to->places[moving->id] = it->second;
            from->places.erase(it);
        }
        if (moving->placed == from->id) const_cast<Doc*>(moving)->placed = to->id;
    }
    std::shared_ptr<Doc> d = std::move(from->docs[index]);
    const bool was_front = from->doc == d.get();
    if (was_front) {  // its view goes with it (in the other split's cells, where it is zoomed to another size)
        const Font &was = pane_font(*from), &now = pane_font(*to);
        d->scroll_x = from->target_x * now.cell_w() / was.cell_w();
        d->scroll_y = std::floor(from->target_y / was.cell_h()) * now.cell_h();
    }
    from->docs.erase(from->docs.begin() + static_cast<std::ptrdiff_t>(index));
    if (from == to && at > index) --at;
    auto bring_front = [](Pane* p, size_t i) {
        p->doc = p->docs[i].get();
        p->tab = i;
        p->scroll_x = p->target_x = p->doc->scroll_x;
        p->scroll_y = p->target_y = p->doc->scroll_y;
        p->cache_rev = ~0ull;
        p->bar->reveal = true;
    };
    if (from->docs.empty()) {
        from->doc = nullptr;
    } else if (was_front) {
        bring_front(from, std::min(index, from->docs.size() - 1));
    } else if (index < from->tab) {
        --from->tab;
    }
    if (to->doc) {
        to->doc->scroll_x = to->target_x;
        to->doc->scroll_y = to->target_y;
    }
    at = std::min(at, to->docs.size());
    to->docs.insert(to->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(d));
    bring_front(to, at);
    if (from->docs.empty() && from != to && last_split(from)) {  // (the first window's only split: an empty file in it)
        Pane* const keep = std::exchange(pane_, from);
        add_doc(0);
        tab_show(0);
        pane_ = keep;
        place_view(pane_);
    } else if (from->docs.empty() && from != to) {
        remove_pane(from);
    }
    pick_theme();
    dirty_ = true;
}

// The pane next to the focused one on that side gets the keyboard.
void App::focus_towards(Edge edge) {
    const bool all = maximize_off(pane_->win);  // (from where it is among the others)
    const Pane& p = *pane_;
    const int cx = (p.x0 + p.x1) / 2, cy = (p.y0 + p.y1) / 2;
    Pane* next = edge == kEdgeLeft    ? split_at(p.x0 - 4, cy)
                 : edge == kEdgeRight ? split_at(p.x1 + 4, cy)
                 : edge == kEdgeTop   ? split_at(cx, p.y0 - 4)
                                      : split_at(cx, p.y1 + 4);
    if (next) {
        focus_pane(next);
        panel_focus(false);
    } else if (all) {
        split_maximize(1);
    }
}

bool App::tab_held(const Pane& p, u64* doc, bool* moving) const {
    if (!drag_ || drag_->kind != kDragTab || drag_->pane != p.id) return false;
    if (doc) *doc = drag_->doc;
    if (moving) *moving = drag_->moving;
    return true;
}

bool App::divider_held() const { return drag_ && drag_->kind == kDragDivider; }

SplitNode* App::divider_under(int px, int py) {
    if (maximized_in(win_on_)) return nullptr;
    return divider_at(tree_on().get(), px, py, std::max(3, static_cast<int>(3 * scale_)));
}

// ---------------------------------------------------------------- input

bool App::splits_key(const SDL_KeyboardEvent& k) {
    const bool cmd = k.mod & kPrimaryMod, shift = k.mod & SDL_KMOD_SHIFT, alt = k.mod & SDL_KMOD_ALT;
    if (k.key == SDLK_ESCAPE && drag_->kind != kDragNone && drag_->moving) {  // changed my mind: put it back
        drag_->kind = kDragNone;
        drag_->moving = drag_->away = false;
        drag_->over = 0;
        for (const std::unique_ptr<Pane>& p : panes_) p->bar->drop = -1;
        dirty_ = true;
        return true;
    }
    if (cmd && !alt && k.key == SDLK_BACKSLASH) {  // a new split to the right (with Shift: below), and Go to file for what goes in it
        if (Pane* fresh = split_pane(pane_, shift ? kEdgeBottom : kEdgeRight)) {
            focus_pane(fresh);
            add_doc(0);  // (what Esc leaves it with: a new file)
            tab_show(0);
            panel_focus(false);
            find_for_split(fresh);
        }
        return true;
    }
    if (cmd && shift && !alt && k.key == SDLK_W) {
        split_close();
        return true;
    }
    if (cmd && alt) {
        switch (k.key) {
            case SDLK_LEFT: focus_towards(kEdgeLeft); return true;
            case SDLK_RIGHT: focus_towards(kEdgeRight); return true;
            case SDLK_UP: focus_towards(kEdgeTop); return true;
            case SDLK_DOWN: focus_towards(kEdgeBottom); return true;
            default: break;
        }
    }
    return false;
}

void App::drag_arm(DragKind kind, u64 doc, const std::string& path, float x, float y) {
    Drag& d = *drag_;
    d.kind = kind;
    d.moving = d.away = d.on_bar = false;
    d.doc = doc;
    d.pane = pane_->id;
    d.path = path;
    d.press_x = d.x = x;
    d.press_y = d.y = y;
    d.over = 0;
    d.edge = kEdgeNone;
    d.ghost_font = ~0u;  // the label is drawn afresh
    d.label.clear();
    if (kind == kDragTab) {
        if (const Doc* held = find_doc(doc)) d.label = held->ed.path.empty() ? "untitled" : std::string(file_name(held->ed.path));
    } else if (kind == kDragGroup) {
        d.label = std::to_string(pane_->docs.size()) + (pane_->docs.size() == 1 ? " tab" : " tabs");
    } else if (kind == kDragFile) {
        d.label = std::string(file_name(path));
    }
}

// A press on a divider takes hold of it.
bool App::splits_mouse_down(const SDL_MouseButtonEvent& b) {
    if (b.button != SDL_BUTTON_LEFT) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    SplitNode* n = divider_under(px, py);
    if (!n) return false;
    Drag& d = *drag_;
    d.kind = kDragDivider;
    d.moving = d.away = false;
    d.over = 0;
    d.node = n;
    return true;
}

bool App::splits_mouse_motion(const SDL_MouseMotionEvent& m) {
    Drag& d = *drag_;
    if (d.kind != kDragNone && !(m.state & SDL_BUTTON_LMASK)) drag_cancel();  // (the button went up where this window did not see it)
    const int px = static_cast<int>(m.x * density_), py = static_cast<int>(m.y * density_);
    if (d.kind == kDragNone) {
        // Over a divider the pointer says which way it moves.
        if (win_ && !dragging_ && !dragging_thumb_) {
            const SplitNode* n = divider_under(px, py);
            const int want = !n ? 0 : n->side_by_side ? 1 : 2;
            if (want != d.cursor) {
                if (!d.across) d.across = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
                if (!d.updown) d.updown = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
                SDL_SetCursor(want == 1 ? d.across : want == 2 ? d.updown : SDL_GetDefaultCursor());
                d.cursor = want;
            }
        }
        return false;
    }
    d.x = m.x;
    d.y = m.y;
    if (d.kind == kDragDivider) {
        SplitNode& n = *d.node;
        const float size = static_cast<float>(n.side_by_side ? n.x1 - n.x0 : n.y1 - n.y0);
        const float at = static_cast<float>(n.side_by_side ? px - n.x0 : py - n.y0);
        if (size > 0) split_sizes().divide(n, std::clamp(at / size, 0.05f, 0.95f));
        for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
        dirty_ = true;
        return true;
    }
    if (!d.moving) {
        if (std::hypot(m.x - d.press_x, m.y - d.press_y) < 5) return false;
        d.moving = true;
    }
    // Out of the window altogether: a tab or a group let go there gets a
    // window of its own, or goes into another of blit's windows there
    // (appwindows.cpp). (The window keeps the mouse while its button is
    // down, so it hears where it goes.)
    d.outside = (d.kind == kDragTab || d.kind == kDragGroup) && (px < 0 || py < 0 || px >= px_w_ || py >= px_h_);
    if (d.outside) {
        d.away = true;
        d.over = 0;
        for (const std::unique_ptr<Pane>& p : panes_) p->bar->drop = -1;
        dirty_ = true;
        return true;
    }
    // Still where it was picked up? A tab inside its own bar is being put
    // in order there (see tabs_mouse_motion); a file over the side panel is
    // going nowhere yet.
    auto nowhere = [&] {
        d.away = false;
        d.over = 0;
        for (const std::unique_ptr<Pane>& p : panes_) p->bar->drop = -1;
        dirty_ = true;
    };
    Pane* src = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == d.pane) src = p.get();
    if (d.kind == kDragFile) {
        if (px < chrome_left()) {
            nowhere();
            return true;
        }
    } else {
        const int slack = font_->cell_h() / 2;
        if (!src) {  // its pane has gone meanwhile
            d.kind = kDragNone;
            nowhere();
            return true;
        }
        if (px >= src->x0 && px < src->x1 && py >= src->y0 - slack && py < src->text_y + slack) {
            nowhere();
            return d.kind == kDragGroup;
        }
    }
    d.away = true;

    // Where would it land?
    d.over = 0;
    d.edge = kEdgeNone;
    d.on_bar = false;
    if (Pane* over = pane_at(px, py)) {
        d.over = over->id;
        if (py < over->text_y) {  // among that pane's tabs: before the one whose middle is right of the mouse
            const int cw = font_->cell_w();
            const double col = static_cast<double>(px - over->x0 - look().edge) / cw + over->bar->scroll;
            d.on_bar = true;
            d.bar_index = 0;
            for (const TabBar::Span& s : over->bar->spans)
                if (col >= (s.x0 + s.x1) * 0.5) ++d.bar_index;
        } else {
            const float rx = static_cast<float>(px - over->x0) / static_cast<float>(std::max(1, over->x1 - over->x0));
            const float ry = static_cast<float>(py - over->text_y) / static_cast<float>(std::max(1, over->y1 - over->text_y));
            const float near[4] = {rx, 1 - rx, ry, 1 - ry};  // left, right, top, bottom
            int best = 0;
            for (int i = 1; i < 4; ++i)
                if (near[i] < near[best]) best = i;
            if (near[best] < kEdgeZone) d.edge = static_cast<Edge>(best);
        }
        // A new split needs room for one more pane, unless what is carried
        // is a pane already (a group, or a pane's only tab).
        const bool whole_pane = d.kind == kDragGroup || (d.kind == kDragTab && src->docs.size() == 1);
        if (d.edge != kEdgeNone && !whole_pane && panes_.size() >= kMaxViews) d.edge = kEdgeNone;
        // Letting go where nothing would change is letting go nowhere.
        if (d.kind != kDragFile && over == src && (d.edge == kEdgeNone || whole_pane)) d.over = 0;
    }
    for (const std::unique_ptr<Pane>& p : panes_) p->bar->drop = d.over == p->id && d.on_bar ? static_cast<int>(d.bar_index) : -1;
    dirty_ = true;
    return true;
}

bool App::splits_mouse_up(const SDL_MouseButtonEvent& b) {
    Drag& d = *drag_;
    if (b.button != SDL_BUTTON_LEFT || d.kind == kDragNone) return false;
    const bool was_drag = d.kind == kDragDivider || d.moving;
    if (d.kind == kDragFile && !d.moving) {
        // A plain click on a file in the tree: open it.
        const std::string path = d.path;
        d.kind = kDragNone;
        panel_activate(path);
        return true;
    }
    if (d.kind == kDragFile && d.moving && panel_drop(d.path, b.x, b.y)) {  // (let go over the tree: moved or copied into a folder)
        d.kind = kDragNone;
        d.moving = d.away = false;
        d.over = 0;
        return true;
    }
    const int bx = static_cast<int>(b.x * density_), by = static_cast<int>(b.y * density_);
    if ((d.kind == kDragTab || d.kind == kDragGroup) && d.moving && (d.outside || bx < 0 || by < 0 || bx >= px_w_ || by >= px_h_)) {
        float gx = b.x, gy = b.y;  // (where on the screen it was let go)
        if (win_) SDL_GetGlobalMouseState(&gx, &gy);
        window_tear(d.pane, d.doc, d.kind == kDragGroup, true, static_cast<int>(std::lround(gx)), static_cast<int>(std::lround(gy)));
    } else if (d.kind != kDragDivider && d.moving && d.away && d.over) {
        drag_drop();
    }
    d.outside = false;
    d.kind = kDragNone;
    d.moving = d.away = false;
    d.over = 0;
    for (const std::unique_ptr<Pane>& p : panes_) p->bar->drop = -1;
    dirty_ = true;
    return was_drag;
}

// Lets go of every drag with nothing dropped: the mouse-up was lost, or the
// window lost the keyboard in the middle of one.
void App::drag_cancel() {
    Drag& d = *drag_;
    if (d.kind != kDragNone) {
        d.kind = kDragNone;
        d.moving = d.away = d.outside = false;
        d.over = 0;
        for (const std::unique_ptr<Pane>& p : panes_) p->bar->drop = -1;
    }
    panel_mouse_up();  // (a resize of the side panel too)
    dragging_ = dragging_thumb_ = false;
    dirty_ = true;
}

// Lets go of what is being carried, where the last mouse movement said.
void App::drag_drop() {
    const Drag d = *drag_;  // (what follows may clear the real one)
    Pane* target = nullptr;
    Pane* src = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (p->id == d.over) target = p.get();
        if (p->id == d.pane) src = p.get();
    }
    if (!target) return;
    // Takes a whole pane to an edge of another: out of the tree, back in there.
    auto move_pane = [&](Pane* p) { pane_beside(p, target, d.edge); };
    switch (d.kind) {
        case kDragTab: {
            size_t index = 0;
            Pane* where = nullptr;
            if (!src || !find_doc(d.doc, &where, &index) || where != src) return;
            if (d.edge != kEdgeNone && src->docs.size() == 1) {
                move_pane(src);  // a pane's only tab is the pane
                focus_pane(src);
            } else if (d.edge != kEdgeNone) {
                Pane* fresh = split_pane(target, d.edge);
                if (!fresh) return;
                move_doc(src, index, fresh, 0);
                focus_pane(fresh);
            } else if (target != src) {
                move_doc(src, index, target, d.on_bar ? d.bar_index : target->docs.size());
                focus_pane(target);
            }
            break;
        }
        case kDragGroup: {
            if (!src || src == target) return;
            if (d.edge != kEdgeNone) {
                move_pane(src);
                focus_pane(src);
            } else {
                // Into the other pane's tabs, in their order, the one that was in front staying in front.
                const u64 front = src->doc ? src->doc->id : 0;
                size_t at = d.on_bar ? std::min(d.bar_index, target->docs.size()) : target->docs.size();
                const u64 target_id = target->id;
                for (size_t n = src->docs.size(); n > 0; --n) move_doc(src, 0, target, at++);  // (the last move lets go of src)
                for (const std::unique_ptr<Pane>& p : panes_)
                    if (p->id == target_id) {
                        focus_pane(p.get());
                        for (size_t i = 0; i < p->docs.size(); ++i)
                            if (p->docs[i]->id == front) tab_show(i);
                    }
            }
            break;
        }
        case kDragFile: {
            if (fs_kind(d.path) == 2) break;  // (a folder of the tree: nothing to open in a split)
            Pane* dest = d.edge != kEdgeNone ? split_pane(target, d.edge) : target;
            if (!dest) dest = target;
            Pane* where = nullptr;
            size_t index = 0;
            const std::string full = full_path(d.path);
            const auto in_dest = std::ranges::find_if(dest->docs, [&](const std::shared_ptr<Doc>& x) { return !x->ed.path.empty() && full_path(x->ed.path) == full; });
            if (in_dest != dest->docs.end()) {  // shown there already: to its tab
                focus_pane(dest);
                tab_show(static_cast<size_t>(in_dest - dest->docs.begin()));
            } else if (find_open(full, &where, &index) && shareable(*where->docs[index])) {  // another split's: shown here too
                focus_pane(dest);
                if (dest->docs.empty()) {
                    add_doc(0);
                    tab_show(0);
                }
                show_also(where, index);
            } else if (find_open(full, &where, &index)) {  // (a picture, a PDF: its tab moves here)
                move_doc(where, index, dest, dest->docs.size());
                focus_pane(dest);
            } else {
                focus_pane(dest);
                if (dest->docs.empty()) {  // a new split: a new file, which the one opened takes the place of
                    add_doc(0);
                    tab_show(0);
                }
                open_path(d.path.c_str());
            }
            panel_focus(false);
            break;
        }
        default: break;
    }
    pick_theme();
    dirty_ = true;
}

// ---------------------------------------------------------------- drawing

// Adds to a frame the lines between panes (a hairline in the colour of a
// box's outline) and, while something is being carried, a wash over where
// it would land and its name under the mouse.
void App::splits_layout(int w, int h, FrameDesc& fd) {
    (void)w;
    (void)h;
    Drag& d = *drag_;
    const int line = look().hair;
    auto bar = [&](int x, int y, int bw, int bh, const float* colour, PaintSite at = PaintSite::current()) {
        if (fd.popup_count >= std::size(fd.popups)) return;
        Popup& p = paint_slot(fd.popups, fd.popup_count++, at);
        p.x = x, p.y = y, p.w = bw, p.h = bh;
        p.cols = p.rows = 1;
        p.pad_x = p.w;  // no cell shows: the box is all margin, in the border's colour
        p.cells = &kBlankCell;
        p.border_px = 0;
        p.bg = colour;
    };
    // (Where a locked size says a divider is, it is thicker, in the accent.)
    const SplitRoom sizes = split_sizes();
    auto divider = [&](auto&& self, const SplitNode* n) -> void {
        if (!n || n->pane) return;
        const bool locked = sizes.governed(*n);
        const int thick = locked ? 2 * line : line;
        const float* colour = locked ? theme_.palette[kInkAccent] : theme_.popup_border;
        if (n->side_by_side) bar(n->b->x0, n->y0, thick, n->y1 - n->y0, colour);
        else bar(n->x0, n->b->y0, n->x1 - n->x0, thick, colour);
        const int near = std::max(3, static_cast<int>(3 * scale_));
        if (n->side_by_side) paint_hit(fd, PaintPart::kDivider, {n->b->x0 - near, n->y0, n->b->x0 + near + 1, n->y1}, "divider");
        else paint_hit(fd, PaintPart::kDivider, {n->x0, n->b->y0 - near, n->x1, n->b->y0 + near + 1}, "divider");
        self(self, n->a.get());
        self(self, n->b.get());
    };
    // (One split maximized: no dividers, and a line in the accent along its top.)
    if (const Pane* all = maximized_in(win_on_)) bar(all->x0, all->y0, all->x1 - all->x0, 2 * line, theme_.palette[kInkAccent]);
    else divider(divider, tree_on().get());

    if (d.kind == kDragNone || d.kind == kDragDivider || !d.moving || !d.away) return;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (p->id != d.over || d.on_bar || p->view >= fd.view_count) continue;
        float* t = fd.views[p->view].tint;
        // (Over the text, not the line numbers: the wash is drawn with the text, and its corners are round.)
        const float x0 = static_cast<float>(p->text_x), x1 = static_cast<float>(p->x1), y0 = static_cast<float>(p->text_y), y1 = static_cast<float>(p->y1);
        const float mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
        t[0] = d.edge == kEdgeRight ? mx : x0;
        t[1] = d.edge == kEdgeBottom ? my : y0;
        t[2] = d.edge == kEdgeLeft ? mx : x1;
        t[3] = d.edge == kEdgeTop ? my : y1;
    }
}

// The name of what is being carried, by the mouse: a small box that floats
// over everything else, so it is added after everything else.
void App::splits_carry_layout(int w, int h, FrameDesc& fd) {
    (void)w;
    (void)h;
    Drag& d = *drag_;
    if (d.kind == kDragNone || d.kind == kDragDivider || !d.moving || !d.away) return;
    if (!d.label.empty() && fd.popup_count < std::size(fd.popups)) {
        if (d.ghost_font != font_->generation()) {
            d.ghost_font = font_->generation();
            d.ghost.resize(width_of(d.label), 1);
            put(d.ghost, *font_, 0, 0, d.label, ink::kStrong);
        }
        const int cw = font_->cell_w(), ch = font_->cell_h();
        const Look l = look();
        Popup& p = fd.popups[fd.popup_count++];
        p.pad_x = l.edge;
        p.pad_y = l.pad_y;
        p.cols = d.ghost.cols;
        p.rows = 1;
        p.w = static_cast<int>(p.cols) * cw + 2 * p.pad_x;
        p.h = ch + 2 * p.pad_y;
        p.x = std::clamp(static_cast<int>(d.x * density_) + cw, 0, std::max(0, px_w_ - p.w));
        p.y = std::clamp(static_cast<int>(d.y * density_) + ch / 2, 0, std::max(0, px_h_ - p.h));
        p.cells = d.ghost.cells.data();
        paint_sites(p, d.ghost);
        p.border_px = static_cast<float>(l.hair);
        p.ui = true;
        fx_float(p, kFxGhost);
        if (l.box > 0) p.opacity *= 0.94f;  // (what it is over shows through a little)
    }
}

BLIT_COMMANDS(Splits, 610) {
    cmds.sent("Split to the right", {key(SDLK_BACKSLASH, kP)});
    cmds.sent("Split below", {key(SDLK_BACKSLASH, kP | kS)});
    cmds.sent("Close the split", {key(SDLK_W, kP | kS)});
    // (Off a Mac the desktop often has Ctrl+Alt+arrows for its workspaces,
    // GNOME's, Xfce's, Cinnamon's: Alt+Shift with Vim's h j k l goes there too;
    // plain Alt+K is the command search's find by keys.)
    auto go = [&](SDL_Keycode arrow, SDL_Keycode letter) { return mac_keys() ? std::vector<Chord>{key(arrow, kP | kA)} : std::vector<Chord>{key(arrow, kP | kA), key(letter, kA | kS)}; };
    cmds.own("Go to the split on the left", go(SDLK_LEFT, SDLK_H), [this] { focus_towards(kEdgeLeft); });
    cmds.own("Go to the split on the right", go(SDLK_RIGHT, SDLK_L), [this] { focus_towards(kEdgeRight); });
    cmds.own("Go to the split above", go(SDLK_UP, SDLK_K), [this] { focus_towards(kEdgeTop); });
    cmds.own("Go to the split below", go(SDLK_DOWN, SDLK_J), [this] { focus_towards(kEdgeBottom); });
    cmds.own("Move the tab to the split on the left", {key(SDLK_LEFT, kP | kA | kS)}, [this] { tab_to_split(kEdgeLeft); });
    cmds.own("Move the tab to the split on the right", {key(SDLK_RIGHT, kP | kA | kS)}, [this] { tab_to_split(kEdgeRight); });
    cmds.own("Move the tab to the split above", {key(SDLK_UP, kP | kA | kS)}, [this] { tab_to_split(kEdgeTop); });
    cmds.own("Move the tab to the split below", {key(SDLK_DOWN, kP | kA | kS)}, [this] { tab_to_split(kEdgeBottom); });
    // (Where every arrow chord is taken, Ctrl+Alt+Shift with H, J, K, L as
    // Vim's arrows: a terminal leaves those to the editor, and Alt+Shift's
    // arrows copy lines, as the Mac's Option+Shift ones do. Vim's Ctrl-W
    // + - < > do it too.)
    auto grow = [&](SDL_Keycode arrow, SDL_Keycode letter) { return mac_keys() ? key(arrow, kP | kC) : key(letter, kP | kA | kS); };
    cmds.own("Make the split wider", {grow(SDLK_RIGHT, SDLK_L)}, [this] { split_grow(true, 1); });
    cmds.own("Make the split narrower", {grow(SDLK_LEFT, SDLK_H)}, [this] { split_grow(true, -1); });
    cmds.own("Make the split taller", {grow(SDLK_DOWN, SDLK_J)}, [this] { split_grow(false, 1); });
    cmds.own("Make the split shorter", {grow(SDLK_UP, SDLK_K)}, [this] { split_grow(false, -1); });
    cmds.own("Make the splits the same size", {}, [this] { splits_equal(); });
    cmds.own("Close the other splits", {}, [this] { split_only(); });
}

}  // namespace blit

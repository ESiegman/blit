// The arrangement of a window's splits as a whole: layout undo and redo
// (each split, close, move and resize a step to go back over:
// layouthistory.hpp), one split given the whole split area for a while,
// and a split's size locked (splittree.hpp).
//
// The steps are found, not told: after each event a cheap key of each
// window's arrangement is compared with the last one, and only when it
// differs is a picture of it taken. So every way there is of changing it (a
// key, a drag, a script, a layout put in place) is a step without knowing.
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <set>

#include <sys/stat.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "applsp.hpp"
#include "appterm.hpp"
#include "datafile.hpp"
#include "layouthistory.hpp"

namespace blit {

namespace {

constexpr size_t kClosedKept = 200;  // files closed whose place is remembered

// (Whether a tab is a new file nobody has typed in: it goes with its split.)
bool blank(const Doc& d) { return d.ed.path.empty() && !d.ed.modified() && d.ed.buf.size() == 0 && d.has_own_text() && d.title.empty(); }

struct Mix {
    u64 key = 1469598103934665603ull;
    void operator()(u64 v) { key = (key ^ v) * 1099511628211ull; }
};

template <typename F>
void each_leaf(const SplitNode* n, F&& fn) {
    if (!n) return;
    if (n->pane) return fn(*n);
    each_leaf(n->a.get(), fn);
    each_leaf(n->b.get(), fn);
}

}  // namespace

struct App::Layouts {
    struct Window {
        LayoutHistory history;
        u64 seen = 0;  // (the key of its arrangement when last looked at)
    };
    std::map<u32, Window> windows;
    u64 run = 0;  // the change under way is one of a run (split_grow): not 0, which
    bool busy = false;  // an arrangement being put back
    // Files closed: where the cursor and the view were, in rows and columns.
    struct Closed {
        std::string path;
        u64 line = 0, col = 0;
        double top = 0, left = 0;
        u64 split = 0;       // where its tab was: the split, and its place in it
        size_t at = 0;
        bool aside = false;  // (closed with another folder: not for "Reopen the closed tab")
    };
    std::vector<Closed> closed;  // the last closed last
};

void App::layouts_create() { layouts_ = std::make_shared<Layouts>(); }

void App::layout_steps_forget() { layouts_->windows.clear(); }

std::pair<size_t, size_t> App::layout_steps() {
    if (!pane_) return {0, 0};
    const auto it = layouts_->windows.find(pane_->win);
    return it == layouts_->windows.end() ? std::pair<size_t, size_t>{0, 0} : std::pair{it->second.history.undos(), it->second.history.redos()};
}

void App::layout_run(u64 key) { layouts_->run = key; }

void App::layout_doc_gone(const Doc& d) {
    if (!layouts_ || d.loading || (d.given.empty() && (d.ed.path.empty() || !d.title.empty()))) return;
    Layouts::Closed c;
    c.path = d.given.empty() ? full_path(d.ed.path) : d.given;  // (a script's document: its address)
    if (d.has_own_text()) {
        const u64 cur = std::min(d.ed.cursor(), d.ed.buf.size());
        c.line = d.ed.buf.line_of(cur);
        c.col = cur - d.ed.buf.line_start(c.line);
    }
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i].get() == &d) {
                c.split = p->id, c.at = i;
                const Font& f = pane_font(*p);
                c.top = (p->doc == &d ? p->target_y : d.scroll_y) / f.cell_h();
                c.left = (p->doc == &d ? p->target_x : d.scroll_x) / f.cell_w();
            }
    std::vector<Layouts::Closed>& all = layouts_->closed;
    std::erase_if(all, [&](const Layouts::Closed& o) { return o.path == c.path; });
    if (all.size() >= kClosedKept) all.erase(all.begin());
    all.push_back(std::move(c));
}

void App::layout_closed_aside() {
    if (layouts_)
        for (Layouts::Closed& c : layouts_->closed) c.aside = true;
}

// A file opened again after it was closed: the cursor and the view where they were.
void App::layout_closed_place(Pane& p, Doc& d, u64 line_was, u64 col, double top, double left) {
    if (!d.has_own_text()) return;
    if (d.loading) {  // (another machine's: there when it comes)
        d.goto_line = line_was, d.goto_col = static_cast<u32>(std::min<u64>(col, ~0u)), d.goto_utf16 = false;
        return;
    }
    const u64 line = std::min<u64>(line_was, d.ed.buf.line_count() - 1);
    u64 off = std::min(d.ed.buf.line_start(line) + col, d.ed.line_end(line));
    for (char c; off > d.ed.buf.line_start(line) && d.ed.buf.read(off, &c, 1) == 1 && (static_cast<unsigned char>(c) & 0xC0) == 0x80;) --off;  // (not inside a character)
    d.ed.move_to(off, false);
    p.scroll_y = p.target_y = top * pane_font(p).cell_h();
    p.scroll_x = p.target_x = left * pane_font(p).cell_w();
}

// The last file closed that is not open now, in the split it was in and at
// its place among the tabs, if that split is still there; again: the one
// closed before it.
void App::tab_reopen() {
    std::vector<Layouts::Closed>& all = layouts_->closed;
    for (size_t k = all.size(); k-- > 0;) {
        Pane* where = nullptr;
        size_t at = 0;
        if (all[k].aside || find_open(all[k].path, &where, &at)) continue;
        const Layouts::Closed c = all[k];
        all.erase(all.begin() + static_cast<std::ptrdiff_t>(k));
        if (c.path.starts_with("/") && fs_kind(c.path) == 0) return notify(c.path + " is no longer there: not opened again", 1);
        const auto was = std::ranges::find_if(panes_, [&](const std::unique_ptr<Pane>& p) { return p->id == c.split; });
        if (was != panes_.end()) focus_pane(was->get());
        if (!open_path(c.path.c_str())) return;
        if (find_open(c.path, &where, &at) && where) {
            focus_pane(where);
            tab_show(at);
            if (where->id == c.split) tab_move(where->tab, std::min(c.at, where->docs.size() - 1));
            layout_closed_place(*where, *where->doc, c.line, c.col, c.top, c.left);
        }
        dirty_ = true;
        return;
    }
    notify("No closed file to open again");
}

// ---------------------------------------------------------------- the steps

LayoutShot App::layout_shot(u32 win) {
    LayoutShot out;
    const SplitNode* root = tree_of_window(win).get();
    if (!root) return out;
    const Pane* const dock = dock_pane();
    const SplitRoom sizes = split_sizes();
    auto walk = [&](auto&& self, const SplitNode& n) -> int {
        const int at = static_cast<int>(out.nodes.size());
        out.nodes.emplace_back();
        if (!n.pane) {
            const int a = self(self, *n.a), b = self(self, *n.b);
            LayoutShot::Node& to = out.nodes[static_cast<size_t>(at)];
            to.side_by_side = n.side_by_side, to.share = n.share, to.governed = sizes.governed(n);
            to.a = a, to.b = b;
            return at;
        }
        const Pane& p = *n.pane;
        LayoutShot::Split s;
        s.id = p.id, s.zoom = p.zoom, s.lock = p.lock;
        s.front = p.doc ? p.doc->id : 0;
        for (const std::shared_ptr<Doc>& d : p.docs) s.tabs.push_back({d->id, d->title.empty() ? full_path(d->ed.path) : std::string(), blank(*d)});
        if (&p == pane_) out.focused = p.id;
        if (&p == dock) out.dock = p.id;
        out.nodes[static_cast<size_t>(at)].split = static_cast<int>(out.splits.size());
        out.splits.push_back(std::move(s));
        return at;
    };
    walk(walk, *root);
    return out;
}

// After each event, and before each frame: every window's arrangement
// looked at, and what changed in it a step. (Not in the middle of a drag,
// nor while a session or a layout is being put in place: one step once done.)
void App::layout_tick() {
    if (!layouts_ || scoped_ || restoring_ || layout_applying_ || layouts_->busy || !pane_ || !split_) return;
    if (divider_held()) return;
    const u64 run = std::exchange(layouts_->run, 0);
    auto look = [&](u32 win) {
        const SplitNode* root = tree_of_window(win).get();
        if (!root) return;
        // A split maximized is so while the keyboard is in it and the splits are those it was given.
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->win != win || !p->maximized) continue;
            const bool left = pane_->win == win && pane_ != p.get() && !pane_->floating;
            if (!left && maximized_in(win) == p.get()) continue;
            p->maximized = 0;
            for (const std::unique_ptr<Pane>& q : panes_) q->cache_rev = ~0ull;
            dirty_ = true;
        }
        Mix mix;
        auto walk = [&](auto&& self, const SplitNode& n) -> void {
            if (!n.pane) {
                mix(n.side_by_side ? 2 : 3);
                mix(std::bit_cast<u32>(n.share));
                self(self, *n.a);
                self(self, *n.b);
                return;
            }
            const Pane& p = *n.pane;
            mix(p.id * 8 + 4);
            mix(static_cast<u64>(std::bit_cast<u32>(p.lock.cols)) << 32 | std::bit_cast<u32>(p.lock.rows));
            mix(reinterpret_cast<uintptr_t>(p.doc));
            for (const std::shared_ptr<Doc>& d : p.docs) mix(d->id * 2 + (d->ed.path.empty() && blank(*d) ? 1 : 0)), mix(d->ed.path.size());
        };
        walk(walk, *root);
        mix(pane_->win == win ? pane_->id : 0);
        Layouts::Window& w = layouts_->windows[win];
        if (mix.key == w.seen) return;
        w.seen = mix.key;
        w.history.note(layout_shot(win), run);
    };
    look(0);
    for (const std::unique_ptr<AppWindow>& w : windows_) look(w->id);
    if (layouts_->windows.size() > windows_.size() + 1) std::erase_if(layouts_->windows, [&](const auto& w) { return w.first && !window_of(w.first); });
}

// One step back (or forward again) in the window with the keyboard. Its
// text is not touched, nothing open is closed; the terminals' split stays
// shown or hidden as it is.
void App::layout_step(bool redo) {
    if (scope_) scope_->end();  // (every window's splits in panes_: a tab may come back from another)
    if (!pane_) return;
    if (peek_pane()) peek_close();
    drawer_close();  // (in no arrangement: its terminals go on, hidden)
    const u32 win = pane_->win;
    Layouts::Window& w = layouts_->windows[win];
    layouts_->run = 0;
    LayoutShot now = layout_shot(win);
    w.history.note(now);
    const std::vector<LayoutShot::Tab> elsewhere = [&] {
        std::vector<LayoutShot::Tab> out;
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->win != win)
                for (const std::shared_ptr<Doc>& d : p->docs) out.push_back({d->id, d->title.empty() ? full_path(d->ed.path) : std::string(), false});
        return out;
    }();
    auto exists = [](const std::string& path) {
        struct stat st;
        return is_remote(path) || (::stat(path.c_str(), &st) == 0 && (S_ISREG(st.st_mode) || is_array_folder(path)));
    };
    // (One that comes to what there is already is passed over: a split whose only tab cannot come back.)
    for (LayoutShot to; redo ? w.history.redo(now, &to) : w.history.undo(now, &to);) {
        if (to.dock && !now.split(to.dock)) to = to.without(to.dock);
        if (const LayoutShot::Split* dock = now.dock && !to.dock ? now.split(now.dock) : nullptr) {
            float above = 0.7f;
            for (const LayoutShot::Node& n : now.nodes)
                if (n.split < 0 && !n.side_by_side && now.nodes[static_cast<size_t>(n.b)].split >= 0 && now.splits[static_cast<size_t>(now.nodes[static_cast<size_t>(n.b)].split)].id == now.dock) above = n.share;
            to = to.with_below(*dock, above);
            if (now.focused == now.dock && to.split(now.dock)) to.focused = now.dock;
        }
        const LayoutPlan plan = layout_plan(to, now, elsewhere, exists);
        if (plan.splits.empty()) {
            w.history.settle(now);
            continue;
        }
        layouts_->busy = true;
        const bool done = layout_carry_out(plan, win);
        layouts_->busy = false;
        LayoutShot after = layout_shot(win);
        w.history.settle(after);
        if (!done || !layout_same(now, after)) return;
        now = std::move(after);
    }
    notify(redo ? "No layout change to redo" : "No layout change to undo");
}

// A window as the plan has it. The splits there are are used again, whole
// (their text size, the terminals in them), and every tab is moved, not
// opened anew: only files closed since are read.
bool App::layout_carry_out(const LayoutPlan& plan, u32 win) {
    const size_t others = static_cast<size_t>(std::ranges::count_if(panes_, [&](const std::unique_ptr<Pane>& p) { return p->win != win; }));
    if (others + plan.splits.size() > kMaxViews) return notify("No room for another split in any window", 1), false;
    lsp().stop_lsp();
    lsp().lsp_close(LspFeature::kPopAll);
    drag_cancel();
    // Tabs come back from the other windows first.
    for (const LayoutPlan::Split& s : plan.splits)
        for (const LayoutPlan::Item& it : s.items) {
            Pane *from = nullptr, *here = nullptr;
            size_t index = 0;
            for (const std::unique_ptr<Pane>& p : panes_)
                for (size_t i = 0; it.doc && i < p->docs.size(); ++i)
                    if (p->docs[i]->id == it.doc) {
                        if (p->win == win) here = p.get();
                        else from = p.get(), index = i;
                    }
            if (here || !from) continue;
            move_doc(from, index, pane_, pane_->docs.size());
        }

    // Each tab's place in each split, kept by the split or, where only one shows it, the file.
    std::map<u64, std::shared_ptr<Doc>> docs;
    std::map<u64, std::pair<int, int>> cells;  // (the cell its scroll is in)
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (p->win != win) continue;
        const std::pair<int, int> cell{pane_font(*p).cell_w(), pane_font(*p).cell_h()};
        for (const std::shared_ptr<Doc>& d : p->docs) {
            Pane::Place at;
            if (const auto kept = p->places.find(d->id); kept != p->places.end()) at = kept->second;
            at.caret = caret_in(*p, *d);
            if (p->doc == d.get()) at.scroll_x = p->target_x, at.scroll_y = p->target_y;
            else if (!at.scrolled) at.scroll_x = d->scroll_x, at.scroll_y = d->scroll_y;
            at.scrolled = true;
            p->places[d->id] = at;
            if (docs.emplace(d->id, d).second || d->placed == p->id) d->scroll_x = at.scroll_x, d->scroll_y = at.scroll_y, cells[d->id] = cell;
        }
    }

    std::vector<std::unique_ptr<Pane>> old;
    for (std::unique_ptr<Pane>& p : panes_)
        if (p->win == win) old.push_back(std::move(p)), old.back()->unwrap();
    for (const auto& [id, d] : docs) d->ed.skip = d->folds.empty() ? nullptr : &d->folds;  // (it may have been one of those splits' soft wrap: made again below)
    std::erase_if(panes_, [](const std::unique_ptr<Pane>& p) { return !p; });
    struct Opens {
        Pane* pane;
        const LayoutPlan::Split* split;
        std::vector<u64> ids;  // (each item's document, once it is there)
    };
    std::vector<Opens> made;
    for (const LayoutPlan::Split& s : plan.splits) {
        Pane* p = nullptr;
        for (std::unique_ptr<Pane>& o : old)
            if (o && o->id == s.id) p = o.get(), panes_.push_back(std::move(o));
        const bool fresh = !p;
        if (fresh) {
            p = add_pane();
            if (std::ranges::none_of(panes_, [&](const std::unique_ptr<Pane>& q) { return q->id == s.id; }) && !dock_hidden_is(s.id)) p->id = s.id;
        }
        p->win = win;
        p->lock = s.lock;
        p->maximized = 0;
        p->docs.clear();
        p->doc = nullptr;
        p->tab = 0;
        if (fresh && s.zoom) pane_zoom(*p, s.zoom);
        Opens& m = made.emplace_back(Opens{p, &s, {}});
        for (const LayoutPlan::Item& it : s.items) {
            const auto d = docs.find(it.doc);
            if (it.doc && d != docs.end()) p->docs.push_back(d->second);
            m.ids.push_back(it.doc && d != docs.end() ? it.doc : 0);
        }
    }
    std::unique_ptr<SplitNode>& tree = tree_of_window(win);
    auto build = [&](auto&& self, int at) -> std::unique_ptr<SplitNode> {
        const LayoutShot::Node& n = plan.nodes[static_cast<size_t>(at)];
        auto out = std::make_unique<SplitNode>();
        out->side_by_side = n.side_by_side, out->share = n.share;
        if (n.split >= 0) out->pane = made[static_cast<size_t>(n.split)].pane;
        else out->a = self(self, n.a), out->b = self(self, n.b);
        return out;
    };
    tree = build(build, 0);
    Pane* focused = made.front().pane;
    for (const Opens& m : made)
        if (m.split->id == plan.focused) focused = m.pane;
    pane_ = focused;

    // What the plan has no place for: a new file with nothing in it goes. (Anything else would be a mistake in the plan: it stays, with the keyboard's split.)
    std::vector<std::shared_ptr<Doc>> going;
    for (const auto& [id, d] : docs) {
        if (std::ranges::any_of(made, [&](const Opens& m) { return std::ranges::find(m.ids, id) != m.ids.end(); })) continue;
        if (blank(*d)) going.push_back(d);
        else focused->docs.push_back(d);
    }
    for (const std::shared_ptr<Doc>& d : going) forget_doc(d.get());

    for (const auto& [id, d] : docs) {
        const int views = views_of(d.get());
        if (views > 1) {
            d->others.app = this;
            d->ed.views = &d->others;
        }
        Pane* only = nullptr;
        const Pane* placed = nullptr;
        for (const std::unique_ptr<Pane>& p : panes_) {
            const bool shows = std::ranges::any_of(p->docs, [&](const std::shared_ptr<Doc>& x) { return x == d; });
            if (!shows) continue;
            only = p.get();
            if (p->id == d->placed) placed = p.get();
            if (views > 1 && !p->places.contains(id)) p->places[id] = {d->ed.caret(), d->scroll_x, d->scroll_y, true};
        }
        if (views == 1) {  // (its place is its own again, in the cells of the split it is in)
            const auto kept = only->places.find(id);
            if (!placed && kept != only->places.end()) {
                d->ed.set_caret(kept->second.caret);
                d->scroll_x = kept->second.scroll_x, d->scroll_y = kept->second.scroll_y;
            } else if (const auto cell = cells.find(id); cell != cells.end()) {
                d->scroll_x *= static_cast<double>(pane_font(*only).cell_w()) / cell->second.first;
                d->scroll_y *= static_cast<double>(pane_font(*only).cell_h()) / cell->second.second;
            }
            only->places.erase(id);
            d->placed = only->id;
        } else if (!placed) {
            d->placed = 0;  // (whichever split shows it next takes its own place)
        }
    }

    // The files closed since, read again, each at its place among the tabs and at the line it was left at.
    std::vector<std::tuple<Pane*, u64, double, double>> tops;
    restoring_ = true;
    ref_filling_ = true;
    for (Opens& m : made) {
        Pane* const p = m.pane;
        pane_ = p;
        u64 stand_in = 0;
        if (p->docs.empty()) {  // (open_path wants a tab in front: the file read takes its place)
            stand_in = add_doc(0)->id;
            tab_show(0);
        }
        for (size_t i = 0; i < m.split->items.size(); ++i) {
            const LayoutPlan::Item& it = m.split->items[i];
            if (it.doc) continue;
            size_t at = 0;  // (after the item before it)
            for (size_t k = 0; k < i; ++k)
                for (size_t t = 0; t < p->docs.size(); ++t)
                    if (m.ids[k] && p->docs[t]->id == m.ids[k]) at = t + 1;
            tab_show(at > 0 ? at - 1 : 0);
            if (!open_path(it.open.c_str(), !is_remote(it.open)) || pane_ != p || p->doc->ed.path.empty()) {
                pane_ = p;
                continue;
            }
            Doc& d = *p->doc;
            m.ids[i] = d.id;
            if (at == 0) tab_move(p->tab, 0);
            const auto was = std::ranges::find(layouts_->closed, it.open, &Layouts::Closed::path);
            if (was != layouts_->closed.end()) layout_closed_place(*p, d, was->line, was->col, was->top, was->left);
        }
        if (stand_in && p->docs.size() > 1)
            for (size_t i = 0; i < p->docs.size(); ++i)
                if (p->docs[i]->id == stand_in && blank(*p->docs[i])) {
                    tab_close(i, true);
                    break;
                }
        // Its tab in front (the one it has now, or the picture's).
        const u64 front = m.split->front < m.ids.size() ? m.ids[m.split->front] : 0;
        size_t at = 0;
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->id == front) at = i;
        tab_show(at);
    }
    ref_filling_ = false;
    restoring_ = false;

    pane_ = focused;
    focused->focused_ns = now_ns();
    old.clear();
    {
        WindowScope scope(*this, windows_.empty() ? -1 : static_cast<int>(win));
        place_panes(px_w_, px_h_);
        for_each_pane([this] {
            wrap_sync(*pane_);
            pane_->target_y = pane_->scroll_y = std::clamp(pane_->target_y, 0.0, std::max(0.0, max_scroll_y()));
            pane_->cache_rev = ~0ull;
        });
    }
    wrap_sync(*pane_);  // (its text's cursor goes by its rows, not another split's)
    place_view(pane_);
    dragging_ = dragging_thumb_ = animating_ = false;
    lsp_pending_ = grammars_pending_ = true;
    vim_attach();
    pick_theme();
    ++session_gen_;
    dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- a split maximized

u64 App::split_key(u32 win) {
    u64 key = 1;
    size_t n = 0;
    each_leaf(tree_of_window(win).get(), [&](const SplitNode& leaf) {
        ++n;
        Mix mix;
        mix(leaf.pane->id);
        key += mix.key;  // (in any order)
    });
    return n < 2 ? 0 : key | 1;
}

Pane* App::maximized_in(u32 win) {
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->maximized && p->win == win && !p->floating) return p->maximized == split_key(win) ? p.get() : nullptr;
    return nullptr;
}

bool App::maximize_off(u32 win) {
    Pane* const p = maximized_in(win);
    if (!p) return false;
    p->maximized = 0;
    if (win == win_on_) place_panes(px_w_, px_h_);
    for (const std::unique_ptr<Pane>& q : panes_) q->cache_rev = ~0ull;
    dirty_ = true;
    return true;
}

// The split with the keyboard over all of its window's split area, the
// others behind it as they were: what runs in them runs on, at the size it
// had. Again, going to another split, or a split made or closed: every one
// where it was. The arrangement itself is not changed (a session saved now
// has it as it is, and there is no step to undo).
void App::split_maximize(int want) {
    if (!pane_) return;
    if (pane_->floating) return notify("A box over the splits cannot be maximized", 1);
    const u32 win = pane_->win;
    const bool on = maximized_in(win) == pane_;
    if (want == (on ? 1 : 0)) return;
    if (on) return void(maximize_off(win));
    const u64 key = split_key(win);
    if (!key) return notify("The only split: it has the whole window", 1);
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->win == win) p->maximized = 0;
    pane_->maximized = key;
    if (win == win_on_) place_panes(px_w_, px_h_);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    dirty_ = true;
}

// ---------------------------------------------------------------- a split's size locked

SplitRoom App::split_sizes() const {
    return SplitRoom(font_->cell_w(), font_->cell_h(), 12 * font_->cell_w(), tabs_px() + 3 * font_->cell_h(), [](Pane& p) -> SplitLock& { return p.lock; });
}

int App::split_ways(const Pane& p) {
    const SplitNode* root = tree_of(&p).get();
    return (split_divided(root, &p, true) ? kLockWidth : 0) | (split_divided(root, &p, false) ? kLockHeight : 0);
}

void App::split_lock(int ways, int want) {
    if (!pane_ || !font_) return;
    if (pane_->floating) return notify("A box over the splits has no size to lock", 1);
    Pane& p = *pane_;
    const SplitNode* leaf = split_leaf(tree_of(&p).get(), &p);
    if (!leaf) return;
    const int locked = (p.lock.cols > 0 ? kLockWidth : 0) | (p.lock.rows > 0 ? kLockHeight : 0);
    const bool on = want < 0 ? (locked & ways) != ways : want > 0;
    if (on) {
        const int can = ways & split_ways(p);
        if (!can) return notify(!split_ways(p) ? "The only split: its size is the window's" : ways == kLockWidth ? "Nothing is beside this split: its width is the window's" : "Nothing is above or below this split: its height is the window's", 1);
        // (Its place in the tree, which a maximized one keeps.)
        if (can & kLockWidth) p.lock.cols = static_cast<float>(std::max(1, leaf->x1 - leaf->x0)) / static_cast<float>(font_->cell_w());
        if (can & kLockHeight) p.lock.rows = static_cast<float>(std::max(1, leaf->y1 - leaf->y0)) / static_cast<float>(font_->cell_h());
    } else {
        if (ways & kLockWidth) p.lock.cols = 0;
        if (ways & kLockHeight) p.lock.rows = 0;
    }
    if (p.win == win_on_) place_panes(px_w_, px_h_);
    dirty_ = true;
}

void App::split_lock_toggle() {
    if (!pane_) return;
    if (pane_->lock.any()) return split_lock(kLockWidth | kLockHeight, 0);
    SplitNode* parent = nullptr;
    split_leaf(tree_of(pane_).get(), pane_, &parent);
    split_lock(!parent || parent->side_by_side ? kLockWidth : kLockHeight, 1);
}

std::string App::split_lock_word(const Pane& p) const {
    if (!p.lock.any()) return {};
    return p.lock.cols > 0 && p.lock.rows > 0 ? "Size locked" : p.lock.cols > 0 ? "Width locked" : "Height locked";
}

// These commands' keys are theirs in every tab: one with keys of its own (a
// list, a table, the settings) would take Cmd+Option+Enter for its Enter.
bool App::layout_key(const SDL_KeyboardEvent& k) {
    static constexpr std::string_view kTitles[] = {"Undo the layout change", "Redo the layout change", "Maximize the split (on or off)", "Lock the split's size (on or off)"};
    if (!(k.mod & kPrimaryMod) || !(k.mod & SDL_KMOD_ALT)) return false;  // (another key given in init.lua is as any command's)
    const std::vector<std::string> has = commands_with_key(k);
    if (has.size() != 1 || std::ranges::find(kTitles, has[0]) == std::end(kTitles)) return false;
    terms().drop_text();
    return command_by_title(has[0], RunBy::kKey);
}

BLIT_COMMANDS(Layouts, 612) {
    cmds.own("Undo the layout change", {key(SDLK_Z, kP | kA)}, [this] { layout_step(false); });
    cmds.own("Redo the layout change", {key(SDLK_Z, kP | kA | kS)}, [this] { layout_step(true); });
    cmds.own("Maximize the split (on or off)", {key(SDLK_RETURN, kP | kA)}, [this] { split_maximize(); }).state = [this] { return pane_ && maximized_in(pane_->win) == pane_ ? 1 : 0; };
    cmds.renamed("Give the split the whole window (on or off)", "Maximize the split (on or off)");
    cmds.renamed("Give the split the whole window, or not", "Maximize the split (on or off)");
    cmds.own("Lock the split's size (on or off)", {key(SDLK_BACKSLASH, kP | kA)}, [this] { split_lock_toggle(); }).state = [this] { return pane_ && pane_->lock.any() ? 1 : 0; };
    cmds.own("Lock the split's width (on or off)", {}, [this] { split_lock(kLockWidth); }).state = [this] { return pane_ && pane_->lock.cols > 0 ? 1 : 0; };
    cmds.own("Lock the split's height (on or off)", {}, [this] { split_lock(kLockHeight); }).state = [this] { return pane_ && pane_->lock.rows > 0 ? 1 : 0; };
}

}  // namespace blit

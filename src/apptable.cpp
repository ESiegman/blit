// The table tabs in the app (tabletabs.hpp has what they show and are
// asked): a CSV or TSV file opened as a table in a tab, or as its text,
// and a SQLite database's tables;
// their views given to them in their tabs' order, each where its tab is;
// keys and the mouse passed to the one they are for; and the find box, the
// clipboard, files opened at a line and text tabs lent to them (Tables,
// their Host).
#include <SDL3/SDL.h>

#include "app.hpp"
#include "remote.hpp"
#include "tabletabs.hpp"

namespace blit {

struct App::Tables final : TableTabs::Host {
    App& app;
    TableTabs tabs;

    explicit Tables(App& a) : app(a), tabs(*this, a.gpu_) {}

    TabLooks looks() override { return app.tab_looks(); }
    float scroll_lines() override { return app.cfg_.scroll_lines; }
    void redraw() override { app.dirty_ = true; }
    void copy(const std::string& text) override {
        if (app.win_) SDL_SetClipboardText(text.c_str());
    }
    void ask_text(u64 doc, const std::string& title, std::function<void(TableView&, const std::string&)> answer) override {
        app.find_choose(kFindInput, title, "", [this, doc, answer = std::move(answer)](const std::string& s) {
            Doc* d = app.find_doc(doc);
            if (d && d->table) answer(*d->table, s);
        });
    }
    void go_to(const std::string& path, u32 line, u32 col) override { app.go_to_place(path, line, col); }
    void retitle(u64 doc, const std::string& title) override {
        if (Doc* d = app.find_doc(doc)) d->title = title;
        app.dirty_ = true;
    }
    void chart_inks(float (*ink)[3]) override {
        const TabLooks lk = app.tab_looks();
        md_ink_colours(*lk.colours, lk.theme->bg, ink);
    }
    void show_text(const std::string& title, const std::string& text) override {
        Doc* d = app.add_doc(app.pane_->tab + 1);
        d->title = title;
        d->read_only = true;
        d->ed.open_bytes({}, text);
        d->ed.mark_saved();
        app.tab_show(app.pane_->tab + 1);
    }
};

// The views open, in their tabs' order (`front`: only those in front of their splits).
std::vector<TableView*> App::table_views(bool front) const {
    std::vector<TableView*> out;
    for (const std::unique_ptr<Pane>& pane : panes_) {
        if (front) {
            if (pane->doc && pane->doc->table) out.push_back(pane->doc->table.get());
            continue;
        }
        for (const std::shared_ptr<Doc>& d : pane->docs)
            if (d->table) out.push_back(d->table.get());
    }
    return out;
}

// A CSV or TSV file as a table in a tab of its own, or a database's tables
// (open_path() sends them here; another machine's CSV comes as text first, and its bytes are given
// here once they are there and it is not a capture: appremote.cpp).
bool App::table_open(const std::string& full, Pane* in, size_t in_at, std::string* bytes) {
    if (!tables_) tables_ = std::make_shared<Tables>(*this);
    auto fresh = std::make_shared<Doc>();
    fresh->ed.path = full;
    fresh->read_only = true;
    fresh->id = next_doc_id_++;
    if (!is_remote(full)) recent_add(full, false);
    fresh->table = tables_->tabs.open(full, fresh->id, bytes);
    if (in && in_at < in->docs.size()) return doc_in_place(in, in_at, std::move(fresh));
    const bool reuse = pane_->doc->ed.path.empty() && !pane_->doc->ed.modified() && pane_->doc->ed.buf.size() == 0 && !pane_->doc->read_only;
    size_t at = pane_->tab + 1;
    if (reuse) {
        stop_lsp();
        forget_doc(pane_->doc);  // (the empty file it takes the place of: nothing may still point at it)
        at = pane_->tab;
        pane_->docs[pane_->tab] = std::move(fresh);
        pane_->doc = pane_->docs[at].get();
        pane_->tab = at;
        pane_->scroll_x = pane_->scroll_y = pane_->target_x = pane_->target_y = 0;
        pane_->cache_rev = ~0ull;
    } else {
        pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(fresh));
    }
    tab_show(at);
    pick_theme();
    dirty_ = true;
    return true;
}

// The table in front as its text, or the CSV or TSV file in front as a table.
void App::table_toggle() {
    Doc& d = *pane_->doc;
    if (d.ed.path.empty() || !TableTabs::is_table_path(d.ed.path)) return notify("Not a CSV or TSV file");
    const std::string path = d.ed.path;
    const bool to_text = d.table != nullptr;
    // One open already, as the other: brought to the front.
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->ed.path == path && (p->docs[i]->table != nullptr) != to_text) {
                focus_pane(p.get());
                tab_show(i);
                return;
            }
    if (!to_text) {
        table_open(path);
        return;
    }
    text_open_ = true;  // (open_path: this once, the file's text, though its table is open)
    open_path(path.c_str());
    text_open_ = false;
}

void App::table_sync() {
    if (tables_) tables_->tabs.sync(table_views(false));
}

void App::table_layout(FrameDesc& fd) {
    if (!tables_) return;
    std::vector<TableTabs::Placed> on_show;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->table) on_show.push_back({pane->doc->table.get(), pane->x0, pane->text_y, pane->x1 - pane->x0, pane->y1 - pane->text_y});
    tables_->tabs.layout(on_show, fd);
}

bool App::table_hit(int px, int py, Pane** pane) {
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->table || !TableTabs::hit(*p->doc->table, px, py)) continue;
        *pane = p.get();
        return true;
    }
    return false;
}

bool App::table_key(const SDL_KeyboardEvent& k) {
    if (!pane_->doc->table || find_open_ || panel_has_keyboard()) return false;
    if (tables_->tabs.key(*pane_->doc->table, k) == TableTabs::Key::kNotMine) return false;
    term_drop_text_ = true;
    dirty_ = true;
    return true;
}

bool App::table_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!table_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    tables_->tabs.wheel(*pane->doc->table, w, SDL_GetModState(), my);
    dirty_ = true;
    return true;
}

// A click gives the tab the keyboard, and the tab the click.
bool App::table_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    const float px = b.x * density_, py = b.y * density_;
    if (!table_hit(static_cast<int>(px), static_cast<int>(py), &pane)) return false;
    focus_pane(pane);
    dirty_ = true;
    tables_->tabs.mouse_down(*pane->doc->table, b, px, py);
    return true;
}

// Over a plot: what is under the pointer, read out.
bool App::table_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!tables_ || dragging_ || dragging_thumb_) return false;
    Pane* pane = nullptr;
    const float px = m.x * density_, py = m.y * density_;
    if (!table_hit(static_cast<int>(px), static_cast<int>(py), &pane)) return false;
    tables_->tabs.mouse_motion(*pane->doc->table, px, py);
    return false;  // (the pointer's shape and the rest still follow it)
}

bool App::tables_busy() const { return tables_ && tables_->tabs.busy(table_views(false)); }

// (The tests: the first table tab in front, else the first behind.)
std::string App::table_dump(std::string_view what) {
    std::vector<TableView*> front = table_views(true);
    if (front.empty()) front = table_views(false);  // (one behind another tab: what Enter opened came to the front)
    if (!tables_ || front.empty()) return "no table tab";
    return what.empty() ? tables_->tabs.dump(*front.front()) : tables_->tabs.dump_more(front.front(), what);
}

// Waits until the tables are read and their workers done (20 s at most).
void App::table_wait() {
    settle_until([&] { return !tables_busy(); }, 20'000);
    frame();
}

}  // namespace blit

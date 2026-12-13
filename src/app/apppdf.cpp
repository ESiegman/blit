// The PDF tabs in the app (pdftabs.hpp has what they show and are asked): a
// PDF opened in a tab; their views given to them in their tabs' order, each
// where its tab is; keys, text, the mouse passed to the one they are for;
// and the looks, the clipboard and the system's opener lent to them (Pdfs,
// their Host).
#include <SDL3/SDL.h>
#include <sys/stat.h>

#include "app.hpp"
#include "pdftabs.hpp"
#include "remote.hpp"
#include "render.hpp"

namespace blit {

struct App::Pdfs final : PdfTabs::Host {
    App& app;
    PdfTabs tabs;

    explicit Pdfs(App& a) : app(a), tabs(*this, *a.gpu_) {}

    TabLooks looks() override { return app.tab_looks(); }
    float scroll_lines() override { return app.cfg_.scroll_lines; }
    void redraw() override { app.dirty_ = true; }
    void copy(const std::string& text) override {
        if (app.win_) SDL_SetClipboardText(text.c_str());
    }
    void open_url(const std::string& url) override { app.open_link(url, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0); }
};

// The views open, in their tabs' order (`front`: only those in front of their splits).
std::vector<PdfView*> App::pdf_views(bool front) const {
    std::vector<PdfView*> out;
    for (const std::unique_ptr<Pane>& pane : panes_) {
        if (front) {
            if (pane->doc && pane->doc->pdf) out.push_back(pane->doc->pdf.get());
            continue;
        }
        for (const std::shared_ptr<Doc>& d : pane->docs)
            if (d->pdf) out.push_back(d->pdf.get());
    }
    return out;
}

// A PDF in a tab of its own (open_path() sends it here).
bool App::pdf_open(const std::string& full) {
    if (!pdfs_) pdfs_ = std::make_shared<Pdfs>(*this);
    auto fresh = std::make_shared<Doc>();
    fresh->ed.path = full;
    fresh->read_only = true;
    fresh->id = next_doc_id_++;
    if (!is_remote(full)) {
        fresh->disk_stamp = PdfTabs::file_stamp(full);
        recent_add(full, false);
    }
    fresh->pdf = pdfs_->tabs.open(full, fresh->id);
    const bool reuse = pane_->doc && pane_->doc->ed.path.empty() && !pane_->doc->ed.modified() && pane_->doc->ed.buf.size() == 0 && !pane_->doc->read_only;
    size_t at = pane_->docs.empty() ? 0 : pane_->tab + 1;  // (a new split, empty: its first)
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

// The PDF open at `full` (in any split): a place on a page (from 0; y in
// points from its top) shown, without the keyboard going to it.
void App::pdf_go_point(const std::string& full, int page, double y) {
    if (!pdfs_) return;
    for (const std::unique_ptr<Pane>& pane : panes_)
        for (const std::shared_ptr<Doc>& d : pane->docs)
            if (d->pdf && d->ed.path == full) {
                pdfs_->tabs.go_point(*d->pdf, page, y);
                dirty_ = true;
                return;
            }
}

// The PDF tab in front: a page shown (from 0), with words found in it.
void App::pdf_show(int page, const std::string& find) {
    if (pdfs_ && pane_->doc->pdf) pdfs_->tabs.show(*pane_->doc->pdf, page, find);
    dirty_ = true;
}

void App::pdf_sync() {
    if (pdfs_) pdfs_->tabs.sync(pdf_views(false));
}

void App::pdf_recheck() {
    if (pdfs_) pdfs_->tabs.recheck(pdf_views(false));
}

void App::pdf_layout(FrameDesc& fd) {
    if (!pdfs_) return;
    std::vector<PdfTabs::Placed> on_show;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->pdf) on_show.push_back({pane->doc->pdf.get(), pane->x0, pane->text_y, pane->x1 - pane->x0, pane->y1 - pane->text_y});
    pdfs_->tabs.layout(on_show, fd);
}

bool App::pdf_hit(int px, int py, Pane** pane) {
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->pdf || !PdfTabs::hit(*p->doc->pdf, px, py)) continue;
        *pane = p.get();
        return true;
    }
    return false;
}

// Text typed into the PDF in front: its password, or what to find.
bool App::pdf_text(const char* text) {
    if (!pane_->doc->pdf || !pdfs_->tabs.text(*pane_->doc->pdf, text)) return false;
    dirty_ = true;
    return true;
}

bool App::pdf_key(const SDL_KeyboardEvent& k) {
    if (!pane_->doc->pdf) return false;
    // `:` (and "Go to page…"): a page asked for by its number.
    if (k.key == SDLK_SEMICOLON && (k.mod & SDL_KMOD_SHIFT) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && PdfTabs::pages(*pane_->doc->pdf) > 0) {
        pdf_page_ask();
        term_drop_text_ = true;
        return true;
    }
    switch (pdfs_->tabs.key(*pane_->doc->pdf, k)) {
        case PdfTabs::Key::kNotMine: return false;
        case PdfTabs::Key::kText: return true;  // (its text comes to pdf_text)
        case PdfTabs::Key::kTookKey: term_drop_text_ = true; [[fallthrough]];
        case PdfTabs::Key::kTook: dirty_ = true; return true;
    }
    return false;
}

// A page of the PDF in front gone to, its number asked for (from 1; past the last, the last).
void App::pdf_page_ask() {
    if (!pane_->doc->pdf || PdfTabs::pages(*pane_->doc->pdf) == 0) return notify("No PDF in front", 1);
    const u64 id = pane_->doc->id;
    find_choose(kFindInput, "Page", {}, [this, id](const std::string& typed) {
        Doc* d = find_doc(id);
        if (!d || !d->pdf) return;
        const int page = std::atoi(typed.c_str());
        if (page < 1) return notify("Not a page number: " + typed, 1);
        PdfTabs::go_page(*d->pdf, page - 1);
        dirty_ = true;
    });
}

bool App::pdf_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!pdf_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    pdfs_->tabs.wheel(*pane->doc->pdf, w, mx, my, SDL_GetModState());
    dirty_ = true;
    return true;
}

bool App::pdf_pinch(float by) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!pdf_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    pdfs_->tabs.pinch(*pane->doc->pdf, by, mx, my);
    dirty_ = true;
    return true;
}

// A click gives the tab the keyboard, and the tab the click. Cmd+click
// (Ctrl+click elsewhere) on a PDF SyncTeX made: the source there (apptex.cpp).
bool App::pdf_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    const float px = b.x * density_, py = b.y * density_;
    if (!pdf_hit(static_cast<int>(px), static_cast<int>(py), &pane)) return false;
    focus_pane(pane);
    dirty_ = true;
    if (b.button == SDL_BUTTON_LEFT && (SDL_GetModState() & kPrimaryMod)) {
        const std::string& pdf = pane->doc->ed.path;
        const std::string stem = pdf.size() > 4 ? pdf.substr(0, pdf.size() - 4) : pdf;
        struct stat st;
        int page = 0;
        double x = 0, y = 0;
        if (!is_remote(pdf) && (::stat((stem + ".synctex.gz").c_str(), &st) == 0 || ::stat((stem + ".synctex").c_str(), &st) == 0) &&
            PdfTabs::point_at(*pane->doc->pdf, px, py, &page, &x, &y)) {
            tex_inverse(pdf, page, x, y);
            return true;
        }
    }
    pdfs_->tabs.mouse_down(*pane->doc->pdf, b, px, py);
    return true;
}

bool App::pdf_mouse_motion(const SDL_MouseMotionEvent& m) {
    for (PdfView* const v : pdf_views(true)) {
        if (!PdfTabs::held(*v)) continue;
        pdfs_->tabs.mouse_motion(*v, m.x * density_, m.y * density_);
        dirty_ = true;
        return true;
    }
    return false;
}

void App::pdf_mouse_up() {
    if (pdfs_)
        for (PdfView* const v : pdf_views(true)) pdfs_->tabs.mouse_up(*v);
}

bool App::pdfs_busy() const { return pdfs_ && pdfs_->tabs.busy(pdf_views(false)); }

// (The tests: the first PDF tab in front.)
std::string App::pdf_dump() {
    const std::vector<PdfView*> front = pdf_views(true);
    return front.empty() ? "no PDF tab" : pdfs_->tabs.dump(*front.front());
}

std::string App::pdf_dump_more(std::string_view what) {
    if (!pdfs_) return what == "clip" ? "copied: " : what == "opened" ? "opened: nothing" : "no PDF tab";
    const std::vector<PdfView*> front = pdf_views(true);
    return pdfs_->tabs.dump_more(front.empty() ? nullptr : front.front(), what);
}

std::string App::pdf_page_rect(int page) {
    const std::vector<PdfView*> front = pdf_views(true);
    return front.empty() ? "none" : PdfTabs::page_rect(*front.front(), page);
}

// Waits until the PDFs have been read and their pages on show drawn (20 s at most).
void App::pdf_wait() {
    settle_until([&] { return !pdfs_busy(); }, 20'000);
    frame();  // (the pages on show drawn as they are now)
}

}  // namespace blit

// The PDF tabs in the app (pdftabs.hpp has what they show and are asked): a
// PDF opened in a tab; their views given to them in their tabs' order, each
// where its tab is; keys, text, the mouse passed to the one they are for;
// and the looks, the clipboard and the system's opener lent to them (Pdfs,
// their Host).
#include <SDL3/SDL.h>
#include <memory>
#include <sys/stat.h>

#include "apppdf.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "pdfpassage.hpp"
#include "pdftabs.hpp"
#include "remote.hpp"
#include "render.hpp"

namespace blit {

struct PdfFeature::Pdfs final : PdfTabs::Host {
    PdfFeature& f;
    PdfTabs tabs;

    explicit Pdfs(PdfFeature& feature) : f(feature), tabs(*this, feature.frame_.renderer()) {}

    TabLooks looks() override { return f.panels_.tab_looks(); }
    float scroll_lines() override { return f.workspace_.config().scroll_lines; }
    void redraw() override { f.status_.redraw(); }
    void copy(const std::string& text) override {
        if (f.workspace_.windowed()) SDL_SetClipboardText(text.c_str());
    }
    void say(const std::string& what) override { f.status_.notify(what, 1); }
    void save(const std::string& path, const PdfPassage& passage, const std::string& text, bool ask) override {
        if (f.on_save) f.on_save(path, passage, text, ask);
    }
    void open_url(const std::string& url) override { f.layout_.open_link(url, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0); }
};

// The views open, in their tabs' order (`front`: only those in front of their splits).
std::vector<PdfView*> PdfFeature::views(bool front) const {
    std::vector<PdfView*> out;
    layout_.each_tab([&](Doc& d, bool in_front) {
        if (d.pdf && (in_front || !front)) out.push_back(d.pdf.get());
    });
    return out;
}

// A PDF in a tab of its own (open_path() sends it here).
bool PdfFeature::open(const std::string& full) {
    if (!pdfs_) pdfs_ = std::make_shared<Pdfs>(*this);
    layout_.view_tab_open(full, [&](Doc& d) {
        if (!is_remote(full)) d.disk_stamp = file_stamp(full);
        d.pdf = pdfs_->tabs.open(full, d.id);
    });
    if (on_opened) on_opened();
    return true;
}

// The PDF open at `full` (in any split): a place on a page (from 0; y in
// points from its top) shown, without the keyboard going to it.
void PdfFeature::go_point(const std::string& full, int page, double y) {
    if (!pdfs_) return;
    bool done = false;
    layout_.each_tab([&](Doc& d, bool) {
        if (done || !d.pdf || d.ed.path != full) return;
        pdfs_->tabs.go_point(*d.pdf, page, y);
        status_.redraw();
        done = true;
    });
}

// The PDF tab in front: a page shown (from 0), with words found in it.
void PdfFeature::show(int page, const std::string& find) {
    Doc* const d = docs_.front_doc();
    if (pdfs_ && d && d->pdf) pdfs_->tabs.show(*d->pdf, page, find);
    status_.redraw();
}

void PdfFeature::show(const PdfPassage& passage) {
    Doc* const d = docs_.front_doc();
    if (pdfs_ && d && d->pdf) pdfs_->tabs.show(*d->pdf, passage);
    status_.redraw();
}

void PdfFeature::passages(Doc& d, const std::vector<PdfPassage>& have) {
    if (pdfs_ && d.pdf) pdfs_->tabs.passages(*d.pdf, have);
    status_.redraw();
}

void PdfFeature::spread() {
    if (Doc* const d = docs_.front_doc(); pdfs_ && d && d->pdf) pdfs_->tabs.spread(*d->pdf);
    status_.redraw();
}

void PdfFeature::pin() {
    if (Doc* const d = docs_.front_doc(); pdfs_ && d && d->pdf) pdfs_->tabs.pin(*d->pdf);
    status_.redraw();
}

void PdfFeature::save(bool ask) {
    if (Doc* const d = docs_.front_doc(); pdfs_ && d && d->pdf) pdfs_->tabs.save(*d->pdf, ask);
    status_.redraw();
}

void PdfFeature::sync() {
    if (pdfs_) pdfs_->tabs.sync(views(false));
}

void PdfFeature::recheck() {
    if (pdfs_) pdfs_->tabs.recheck(views(false));
}

void PdfFeature::gone() { pdfs_.reset(); }

void PdfFeature::layout(FrameDesc& fd) {
    if (!pdfs_) return;
    std::vector<PdfTabs::Placed> on_show;
    layout_.each_split([&](Pane*, Doc& d, int x, int y, int w, int h) {
        if (d.pdf) on_show.push_back({d.pdf.get(), x, y, w, h});
    });
    pdfs_->tabs.layout(on_show, fd);
}

// The PDF tab in front of its split under a point (null: none), and its split.
Doc* PdfFeature::hit(int px, int py, Pane** split) {
    Doc* found = nullptr;
    layout_.each_split([&](Pane* p, Doc& d, int, int, int, int) {
        if (found || !d.pdf || !PdfTabs::hit(*d.pdf, px, py)) return;
        found = &d;
        if (split) *split = p;
    });
    return found;
}

// Text typed into the PDF in front: its password, or what to find.
bool PdfFeature::text(const char* text) {
    Doc* const d = docs_.front_doc();
    if (!d || !d->pdf || !pdfs_->tabs.text(*d->pdf, text)) return false;
    status_.redraw();
    return true;
}

bool PdfFeature::asks_password() const {
    const Doc* const d = docs_.front_doc();
    return d && d->pdf && PdfTabs::locked(*d->pdf);
}

bool PdfFeature::key(const SDL_KeyboardEvent& k) {
    Doc* const d = docs_.front_doc();
    if (!d || !d->pdf) return false;
    // `:` (and "Go to page…"): a page asked for by its number.
    if (k.key == SDLK_SEMICOLON && (k.mod & SDL_KMOD_SHIFT) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && PdfTabs::pages(*d->pdf) > 0) {
        page_ask();
        panels_.key_taken();
        return true;
    }
    switch (pdfs_->tabs.key(*d->pdf, k)) {
        case PdfTabs::Key::kNotMine: return false;
        case PdfTabs::Key::kText: return true;  // (its text comes to text())
        case PdfTabs::Key::kTookKey: panels_.key_taken(); [[fallthrough]];
        case PdfTabs::Key::kTook: status_.redraw(); return true;
    }
    return false;
}

// A page of the PDF in front gone to, its number asked for (from 1; past the last, the last).
void PdfFeature::page_ask() {
    const Doc* const front = docs_.front_doc();
    if (!front || !front->pdf || PdfTabs::pages(*front->pdf) == 0) return status_.notify("No PDF in front", 1);
    const u64 id = front->id;
    status_.ask("Page", {}, [this, id](const std::string& typed) {
        Doc* d = docs_.find_doc(id);
        if (!d || !d->pdf) return;
        const int page = std::atoi(typed.c_str());
        if (page < 1) return status_.notify("Not a page number: " + typed, 1);
        PdfTabs::go_page(*d->pdf, page - 1);
        status_.redraw();
    });
}

bool PdfFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    Doc* const d = hit(static_cast<int>(mx), static_cast<int>(my), nullptr);
    if (!d) return false;
    pdfs_->tabs.wheel(*d->pdf, w, mx, my, SDL_GetModState());
    status_.redraw();
    return true;
}

bool PdfFeature::pinch(float by) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    Doc* const d = hit(static_cast<int>(mx), static_cast<int>(my), nullptr);
    if (!d) return false;
    pdfs_->tabs.pinch(*d->pdf, by, mx, my);
    status_.redraw();
    return true;
}

// A click gives the tab the keyboard, and the tab the click. Cmd+click
// (Ctrl+click elsewhere) on a PDF SyncTeX made: the source there (apptex.cpp).
bool PdfFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    const float px = b.x * frame_.density(), py = b.y * frame_.density();
    Pane* split = nullptr;
    Doc* const d = hit(static_cast<int>(px), static_cast<int>(py), &split);
    if (!d) return false;
    input_.keys_back(split);
    status_.redraw();
    if (b.button == SDL_BUTTON_LEFT && (SDL_GetModState() & kPrimaryMod)) {
        const std::string& pdf = d->ed.path;
        const std::string stem = pdf.size() > 4 ? pdf.substr(0, pdf.size() - 4) : pdf;
        struct stat st;
        int page = 0;
        double x = 0, y = 0;
        if (!is_remote(pdf) && (::stat((stem + ".synctex.gz").c_str(), &st) == 0 || ::stat((stem + ".synctex").c_str(), &st) == 0) &&
            PdfTabs::point_at(*d->pdf, px, py, &page, &x, &y)) {
            tex_inverse(pdf, page, x, y);
            return true;
        }
    }
    pdfs_->tabs.mouse_down(*d->pdf, b, px, py);
    return true;
}

bool PdfFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    for (PdfView* const v : views(true)) {
        if (!PdfTabs::held(*v)) continue;
        pdfs_->tabs.mouse_motion(*v, m.x * frame_.density(), m.y * frame_.density());
        status_.redraw();
        return true;
    }
    return false;
}

void PdfFeature::mouse_up() {
    if (pdfs_)
        for (PdfView* const v : views(true)) pdfs_->tabs.mouse_up(*v);
}

bool PdfFeature::busy() const { return pdfs_ && pdfs_->tabs.busy(views(false)); }

// (The tests: the first PDF tab in front.)
std::string PdfFeature::dump() {
    const std::vector<PdfView*> front = views(true);
    return front.empty() ? "no PDF tab" : pdfs_->tabs.dump(*front.front());
}

std::string PdfFeature::dump_more(std::string_view what) {
    if (!pdfs_) return what == "clip" ? "copied: " : what == "opened" ? "opened: nothing" : "no PDF tab";
    const std::vector<PdfView*> front = views(true);
    return pdfs_->tabs.dump_more(front.empty() ? nullptr : front.front(), what);
}

std::string PdfFeature::page_rect(int page) {
    const std::vector<PdfView*> front = views(true);
    return front.empty() ? "none" : PdfTabs::page_rect(*front.front(), page);
}

// Waits until the PDFs have been read and their pages on show drawn (20 s at most).
void PdfFeature::wait() {
    tasks_.settle_until([&] { return !busy(); }, 20'000);
    frame_.frame_now();  // (the pages on show drawn as they are now)
}

}  // namespace blit

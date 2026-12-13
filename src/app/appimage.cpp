// Pictures in the app: the store (picturestore.hpp) the image tabs, the
// Markdown preview and notebooks ask for pictures, made when one is first
// asked for; the image tabs (imagetabs.hpp) opened, given their views in
// their tabs' order, each where its tab is, and the keys and the mouse;
// and an SVG's picture beside its text (Cmd+Shift+V). Pictures holds both,
// and lends the tabs the app's looks (their Host).
#include <SDL3/SDL.h>

#include "app.hpp"
#include "appplots.hpp"
#include "apphdl.hpp"
#include "appjson.hpp"
#include "appreport.hpp"
#include "appdocsets.hpp"
#include "imagetabs.hpp"
#include "inspect.hpp"
#include "picturestore.hpp"
#include "remote.hpp"
#include "render.hpp"

namespace blit {

struct App::Pictures final : ImageTabs::Host {
    App& app;
    PictureStore store;
    ImageTabs tabs;

    explicit Pictures(App& a) : app(a), store(*a.gpu_), tabs(*this, store, *a.gpu_) {}

    TabLooks looks() override { return app.tab_looks(); }
    float scroll_lines() override { return app.cfg_.scroll_lines; }
    void ask(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answer) override {
        app.find_choose(kFindInput, prompt, typed, [this, answer = std::move(answer)](const std::string& t) {
            answer(t);
            app.dirty_ = true;
        });
    }
};

App::Pictures& App::pictures() {
    if (!pictures_) pictures_ = std::make_shared<Pictures>(*this);
    return *pictures_;
}

// Cmd+Shift+V on an SVG: its picture in a tab beside it, drawn again each
// time the file is saved (the picture store watches the file). The tab has
// no path of its own, as a Markdown preview has none: going to the file, the
// session and the scripts see only the text.
void App::svg_preview() {
    Doc& src = *pane_->doc;
    if (src.image && ImageTabs::source(*src.image)) {  // (from the picture: back to its text)
        Pane* p = nullptr;
        size_t at = 0;
        if (find_doc(ImageTabs::source(*src.image), &p, &at)) {
            focus_pane(p);
            tab_show(at);
        }
        return;
    }
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->image && ImageTabs::source(*p->docs[i]->image) == src.id) {
                Pane* const editing = pane_;
                pane_ = p.get();
                tab_show(i);
                focus_pane(editing);
                dirty_ = true;
                return;
            }
    const std::string full = full_path(src.ed.path);
    const u64 id = src.id;
    Pane* const editing = pane_;
    Pane* into = split_pane(editing, kEdgeRight);
    if (!into) into = editing;
    pane_ = into;
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "Preview: " + full.substr(full.find_last_of('/') + 1);
    d->read_only = true;
    d->image = pictures().tabs.open(full, id);
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i].get() == d) tab_show(i);
    focus_pane(editing);
    dirty_ = true;
}

// Cmd+Shift+V: an SVG's picture, a notebook's view (shown or closed), or a
// Markdown preview (of a Markdown file, or a new one of no language yet).
// Anything else is refused on the bottom line: a report or a log drawn as
// Markdown is mangled.
void App::preview_open() {
    const Doc& d = *pane_->doc;
    if ((d.image && ImageTabs::source(*d.image)) || (!d.image && !d.md && ImageTabs::is_svg_path(d.ed.path))) svg_preview();
    else if (d.nb || (d.md && md_notebook(d))) nb_view_toggle();
    else if (fpga_reports().here()) fpga_reports().tables();  // (an FPGA tool's report: its tables)
    else if (d.has_own_text() && !d.jtree && !d.nb && (d.ed.path.ends_with(".json") || d.ed.path.ends_with(".geojson") || file_language() == "json")) json_trees().tree_open();  // (JSON: as a tree)
    else if (d.has_own_text() && docset_pages().is_markup_path(d.ed.path)) docset_pages().markup_open();  // (reStructuredText, Org, AsciiDoc…: through their programs)
    else if (d.md || (d.has_own_text() && (file_language() == "markdown" || (d.ed.path.empty() && d.lang.empty())))) md_open();
    else notify("No preview: " + (!d.title.empty() ? d.title : d.ed.path.empty() ? std::string("untitled") : d.ed.path.substr(d.ed.path.find_last_of('/') + 1)) + " is not Markdown, another markup, a notebook or an SVG");
}

const PictureInfo* App::picture(const std::string& path) { return pictures().store.get(path); }

std::shared_ptr<ImageView> App::picture_view(const std::string& name) { return pictures().tabs.open(name); }

std::shared_ptr<ImageView> App::picture_compare_view(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) {
    return pictures().tabs.open_compare(a, b, name_a, name_b);
}

const PictureInfo* App::picture_made(const std::string& name, const u8* rgba, int w, int h, bool opaque) { return pictures().store.made(name, rgba, w, h, opaque); }

size_t App::pictures_unmade(const std::function<bool(const std::string&)>& named) { return pictures_ ? pictures_->store.unmade(named) : 0; }

u32 App::picture_gpu(const std::string& path, double w, double h) { return pictures_ ? pictures_->store.gpu(path, w, h, frames_) : 0; }

void App::picture_sync() {
    if (!pictures_) return;
    if (pictures_->store.sync(frames_)) dirty_ = true;
    if (pictures_->tabs.sync()) dirty_ = true;  // (an inspector's file read)
}

void App::picture_drawn() {
    if (pictures_) pictures_->store.drawn(frames_);
}

void App::picture_recheck() {
    if (!pictures_) return;
    pictures_->store.recheck();
    pictures_->tabs.recheck();
}

bool App::pictures_busy() const { return pictures_ && (pictures_->store.busy() || pictures_->tabs.busy()); }

u64 App::pictures_gen() const { return pictures_ ? pictures_->store.gen() : 0; }

// An image file in a tab of its own (open_path() sends it here). It stays
// a document with the file's path, for the tab and for finding it again,
// with no text.
bool App::image_open(const std::string& full, bool data) {
    return image_open_view(full, data ? pictures().tabs.open_data(full) : pictures().tabs.open(full));
}

bool App::picture_open_remote(const std::string& overview, InspectRemote remote) {
    return image_open_view(overview, pictures().tabs.open_remote(overview, std::move(remote)));
}

bool App::image_open_view(const std::string& full, std::shared_ptr<ImageView> view) {
    auto fresh = std::make_shared<Doc>();
    fresh->ed.path = full;
    fresh->read_only = true;
    fresh->id = next_doc_id_++;
    if (!is_remote(full)) {
        fresh->disk_stamp = PictureStore::file_stamp(full);
        recent_add(full, false);
    }
    fresh->image = std::move(view);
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

// The pictures nobody has drawn for a minute let go (those of open image
// tabs kept), and the image tabs on show drawn.
void App::image_layout(FrameDesc& fd) {
    if (!pictures_) return;
    std::vector<std::string> keep;
    for (const std::unique_ptr<Pane>& pane : panes_)
        for (const std::shared_ptr<Doc>& d : pane->docs)
            if (d->image) keep.push_back(ImageTabs::path(*d->image));
    pictures_->store.tidy(keep);
    std::vector<ImageTabs::Placed> on_show;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->image) on_show.push_back({pane->doc->image.get(), pane->x0, pane->text_y, pane->x1 - pane->x0, pane->y1 - pane->text_y});
    pictures_->tabs.layout(on_show, fd, frames_);
}

bool App::image_hit(int px, int py, Pane** pane) {
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->image || !ImageTabs::hit(*p->doc->image, px, py)) continue;
        *pane = p.get();
        return true;
    }
    return false;
}

bool App::image_key(const SDL_KeyboardEvent& k) {
    if (!pane_->doc->image || !pictures().tabs.key(*pane_->doc->image, k)) return false;
    term_drop_text_ = true;  // (a key's text is not typed after it)
    dirty_ = true;
    return true;
}

// The wheel moves a zoomed picture; with Cmd (or Ctrl), it zooms, about the mouse.
bool App::image_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!image_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    if (!(SDL_GetModState() & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) && plots().wheel(pane->doc, w.y, mx, my)) return true;  // (a live figure: zoomed in its process)
    pictures().tabs.wheel(*pane->doc->image, w, mx, my, SDL_GetModState());
    dirty_ = true;
    return true;
}

bool App::image_pinch(float by) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!image_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    pictures().tabs.pinch(*pane->doc->image, by, mx, my);
    dirty_ = true;
    return true;
}

// A click gives the tab the keyboard, and the tab the click.
bool App::image_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    const float px = b.x * density_, py = b.y * density_;
    if (!image_hit(static_cast<int>(px), static_cast<int>(py), &pane)) return false;
    focus_pane(pane);
    dirty_ = true;
    if (plots().mouse_down(pane->doc, b, px, py)) return true;  // (a live figure's axes: panned in its process)
    if (b.button == SDL_BUTTON_LEFT && hdl().schematic_click(*pane->doc, px, py)) return true;  // (a schematic's node: chosen)
    pictures().tabs.mouse_down(*pane->doc->image, b, px, py);
    return true;
}

bool App::image_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (plots().mouse_motion(m.x * density_, m.y * density_, (m.state & SDL_BUTTON_LMASK) != 0)) return true;
    for (const std::unique_ptr<Pane>& pane : panes_) {
        if (!pane->doc || !pane->doc->image || !ImageTabs::held(*pane->doc->image)) continue;
        pictures().tabs.mouse_motion(*pane->doc->image, m.x * density_, m.y * density_);
        dirty_ = true;
        return true;
    }
    // (Not held: an inspector's value under the mouse, on its bottom row.)
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->image && ImageTabs::is_data(*pane->doc->image) && pictures().tabs.hover(*pane->doc->image, m.x * density_, m.y * density_)) dirty_ = true;
    return false;
}

void App::image_mouse_up() {
    plots().mouse_up();
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->image) ImageTabs::mouse_up(*pane->doc->image);
}

// "Compare the picture with another…": the picture in front (or the file)
// and one chosen, in the inspector, in a tab beside it: A this one, B that.
void App::picture_compare_pick() {
    const Doc& d = *pane_->doc;
    std::string a = d.image ? ImageTabs::path(*d.image) : full_path(d.ed.path);
    if (a.empty() || (!d.image && !ImageTabs::is_picture_path(a) && !ImageTabs::is_data_path(a))) return notify("Not a picture", 1);
    find_choose(kFindOpen, "Compare " + a.substr(a.find_last_of('/') + 1) + " with", "", [this, a](const std::string& chosen) {
        if (chosen.empty()) return;
        const std::string b = full_path(chosen);
        auto leaf = [](const std::string& p) { return p.substr(p.find_last_of('/') + 1); };
        Doc* nd = add_doc(pane_->tab + 1);
        nd->title = leaf(a) + " \xE2\x87\x84 " + leaf(b);
        nd->read_only = true;
        nd->image = pictures().tabs.open_compare(a, b, leaf(a), leaf(b) == leaf(a) ? "B" : leaf(b));
        tab_show(pane_->tab + 1);
        dirty_ = true;
    });
}

// The image tab in front (the first there is), as the tests see it.
std::string App::image_dump() {
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->image) return pictures().tabs.dump(*pane->doc->image);
    return "no image tab";
}

// For the tests: `ms` milliseconds of what the main loop does (events
// taken in, a frame drawn whenever one is asked for), and how many frames
// were drawn in them, and how many times something woke it. An animation
// on show draws one for each of its frames, and nothing else draws any.
// (The display's own events, as the desktop settles about the window, are
// handled and not counted: the system's, not anything of blit's waking it.
// GitHub's runner, 2026-12-04: its usable bounds changed mid-measure.)
std::string App::picture_frames(int ms) {
    const u64 until = now_ns() + static_cast<u64>(std::max(0, ms)) * 1'000'000ull;
    const u64 before = frames_;
    u64 woken = 0;
    std::string what;  // (what woke it, when anything did: each event's type, and a user event's code, which says whose)
    auto note = [&](const SDL_Event& e) {
        char buf[32];
        if (e.type == SDL_EVENT_USER) std::snprintf(buf, sizeof buf, "user %d", e.user.code);
        else std::snprintf(buf, sizeof buf, "0x%x", static_cast<unsigned>(e.type));
        what += (what.empty() ? "" : ", ") + std::string(buf);
    };
    auto display = [](const SDL_Event& e) { return e.type >= SDL_EVENT_DISPLAY_FIRST && e.type < SDL_EVENT_WINDOW_FIRST; };
    while (now_ns() < until) {
        SDL_Event e;
        bool woke = false;
        while (SDL_PollEvent(&e)) {
            if (!display(e)) woke = true, note(e);
            handle(e);
        }
        woken += woke;
        if (dirty_) frame();
        SDL_Delay(1);
    }
    return std::to_string(frames_ - before) + " frames drawn, woken " + std::to_string(woken) + " times" + (what.empty() ? "" : " (" + what + ")");
}

// Waits until every picture asked for has been read (40 s at most: one on
// another machine may wait for the connection).
void App::picture_wait() {
    settle_until([&] { return !pictures_busy(); }, 40'000);
}

}  // namespace blit

// Pictures in the app: the store (picturestore.hpp) the image tabs, the
// Markdown preview and notebooks ask for pictures, made when one is first
// asked for; the image tabs (imagetabs.hpp) opened, given their views in
// their tabs' order, each where its tab is, and the keys and the mouse;
// and an SVG's picture beside its text (Cmd+Shift+V). Pictures holds both,
// and lends the tabs the app's looks (their Host).
#include <SDL3/SDL.h>

#include "appimage.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "inspect.hpp"
#include "picturestore.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "strutil.hpp"

namespace blit {

struct ImagesFeature::Pictures final : ImageTabs::Host {
    ImagesFeature& f;
    PictureStore store;
    ImageTabs tabs;

    explicit Pictures(ImagesFeature& feature) : f(feature), store(feature.frame_.renderer()), tabs(*this, store, feature.frame_.renderer()) {}

    TabLooks looks() override { return f.panels_.tab_looks(); }
    float scroll_lines() override { return f.workspace_.config().scroll_lines; }
    void ask(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answer) override {
        f.status_.ask(prompt, typed, [this, answer = std::move(answer)](const std::string& t) {
            answer(t);
            f.status_.redraw();
        });
    }
    void copy(std::function<bool(std::stop_token, PictureCopy*)> make) override {
        f.tasks_.job([f = &f, make = std::move(make)](std::stop_token stop) -> std::function<void()> {
            auto got = std::make_shared<PictureCopy>();
            const bool ok = make(stop, got.get());
            return [f, got, ok] {
                if (!ok) return f->status_.notify("Not copied: " + (got->why.empty() ? std::string("the picture could not be read") : got->why), 1);
                f->input_.clip_put_picture(std::move(got->png));
                f->status_.notify("Copied the picture (" + std::to_string(got->w) + " x " + std::to_string(got->h) + ")");
            };
        });
    }
};

ImagesFeature::ImagesFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools,
                             FrameAccess& frame, LayoutAccess& layout, InputAccess& input, ViewAccess& views)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), frame_(frame), layout_(layout),
      input_(input), views_(views) {}
ImagesFeature::~ImagesFeature() = default;

ImagesFeature::Pictures& ImagesFeature::pictures() {
    if (!pictures_) pictures_ = std::make_shared<Pictures>(*this);
    return *pictures_;
}

// Cmd+Shift+V on an SVG: its picture in a tab beside it, drawn again each
// time the file is saved (the picture store watches the file). The tab has
// no path of its own, as a Markdown preview has none: going to the file, the
// session and the scripts see only the text.
void ImagesFeature::svg_preview() {
    Doc* const front = docs_.front_doc();
    if (!front) return;
    Doc& src = *front;
    if (src.image && ImageTabs::source(*src.image)) {  // (from the picture: back to its text)
        Pane* p = nullptr;
        size_t at = 0;
        if (layout_.tab_find(ImageTabs::source(*src.image), &p, &at)) layout_.tab_focus_at(p, at);
        return;
    }
    u64 shown = 0;
    if (!layout_.preview_here()) layout_.each_tab([&](Doc& d, bool) {
        if (!shown && d.image && ImageTabs::source(*d.image) == src.id) shown = d.id;
    });
    if (shown) {
        layout_.tab_to_front(shown);
        status_.redraw();
        return;
    }
    const std::string full = full_path(src.ed.path);
    const u64 id = src.id;
    Pane* const editing = input_.keys_split();
    Pane* into = layout_.split_beside(editing);
    if (!into) into = editing;
    Doc* d = layout_.new_doc_in(into);
    d->title = "Preview: " + full.substr(full.find_last_of('/') + 1);
    d->read_only = true;
    d->image = pictures().tabs.open(full, id);
    input_.keys_back(editing);
    status_.redraw();
}

const PictureInfo* ImagesFeature::get(const std::string& path) { return pictures().store.get(path); }

std::shared_ptr<ImageView> ImagesFeature::view(const std::string& name) { return pictures().tabs.open(name); }

std::shared_ptr<ImageView> ImagesFeature::compare_view(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) {
    return pictures().tabs.open_compare(a, b, name_a, name_b);
}

const PictureInfo* ImagesFeature::made(const std::string& name, const u8* rgba, int w, int h, bool opaque) { return pictures().store.made(name, rgba, w, h, opaque); }

size_t ImagesFeature::unmade(const std::function<bool(const std::string&)>& named) { return pictures_ ? pictures_->store.unmade(named) : 0; }

u32 ImagesFeature::gpu(const std::string& path, double w, double h) { return pictures_ ? pictures_->store.gpu(path, w, h, views_.frames()) : 0; }

void ImagesFeature::sync() {
    if (!pictures_) return;
    if (pictures_->store.sync(views_.frames())) status_.redraw();
    if (pictures_->tabs.sync()) status_.redraw();  // (an inspector's file read)
}

void ImagesFeature::drawn() {
    if (pictures_) pictures_->store.drawn(views_.frames());
}

void ImagesFeature::recheck() {
    if (!pictures_) return;
    pictures_->store.recheck();
    pictures_->tabs.recheck();
}

bool ImagesFeature::busy() const { return pictures_ && (pictures_->store.busy() || pictures_->tabs.busy()); }

u64 ImagesFeature::gpu_bytes() const { return pictures_ ? pictures_->store.gpu_bytes() : 0; }

u64 ImagesFeature::gen() const { return pictures_ ? pictures_->store.gen() : 0; }

void ImagesFeature::gone() { pictures_.reset(); }

// An image file in a tab of its own (open_path() sends it here). It stays
// a document with the file's path, for the tab and for finding it again,
// with no text.
bool ImagesFeature::open(const std::string& full, bool data) {
    tab_open(full, data ? pictures().tabs.open_data(full) : pictures().tabs.open(full));
    return true;
}

bool ImagesFeature::open_remote(const std::string& overview, InspectRemote remote) {
    tab_open(overview, pictures().tabs.open_remote(overview, std::move(remote)));
    return true;
}

void ImagesFeature::tab_open(const std::string& full, std::shared_ptr<ImageView> view) {
    layout_.view_tab_open(full, [&](Doc& d) {
        if (!is_remote(full)) d.disk_stamp = PictureStore::file_stamp(full);
        d.image = std::move(view);
    });
}

void ImagesFeature::layout(FrameDesc& fd) {
    if (!pictures_) return;
    std::vector<std::string> keep;
    layout_.each_tab([&](Doc& d, bool) {
        if (d.image) keep.push_back(ImageTabs::path(*d.image));
    });
    pictures_->store.tidy(keep);
    std::vector<ImageTabs::Placed> on_show;
    layout_.each_split([&](Pane*, Doc& d, int x, int y, int w, int h) {
        if (d.image) on_show.push_back({d.image.get(), x, y, w, h});
    });
    pictures_->tabs.layout(on_show, fd, views_.frames());
}

Doc* ImagesFeature::hit(int px, int py, Pane** split) {
    Doc* found = nullptr;
    layout_.each_split([&](Pane* p, Doc& d, int, int, int, int) {
        if (found || !d.image || !ImageTabs::hit(*d.image, px, py)) return;
        found = &d;
        if (split) *split = p;
    });
    return found;
}

bool ImagesFeature::key(const SDL_KeyboardEvent& k) {
    Doc* const d = docs_.front_doc();
    if (!d || !d->image || !pictures().tabs.key(*d->image, k)) return false;
    panels_.key_taken();  // (a key's text is not typed after it)
    status_.redraw();
    return true;
}

// The wheel moves a zoomed picture; with Cmd (or Ctrl), it zooms, about the mouse.
bool ImagesFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    Doc* const d = hit(static_cast<int>(mx), static_cast<int>(my), nullptr);
    if (!d) return false;
    if (!(SDL_GetModState() & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) && views_.plot_wheel(d, w.y, mx, my)) return true;  // (a live figure: zoomed in its process)
    pictures().tabs.wheel(*d->image, w, mx, my, SDL_GetModState());
    status_.redraw();
    return true;
}

bool ImagesFeature::pinch(float by) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    Doc* const d = hit(static_cast<int>(mx), static_cast<int>(my), nullptr);
    if (!d) return false;
    pictures().tabs.pinch(*d->image, by, mx, my);
    status_.redraw();
    return true;
}

// A click gives the tab the keyboard, and the tab the click.
bool ImagesFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    const float px = b.x * frame_.density(), py = b.y * frame_.density();
    Pane* split = nullptr;
    Doc* const d = hit(static_cast<int>(px), static_cast<int>(py), &split);
    if (!d) return false;
    input_.keys_back(split);
    status_.redraw();
    if (views_.plot_mouse_down(d, b, px, py)) return true;  // (a live figure's axes: panned in its process)
    if (b.button == SDL_BUTTON_LEFT && hdl_tools_.schematic_click(*d, px, py)) return true;  // (a schematic's node: chosen)
    if (b.button == SDL_BUTTON_LEFT && panels_.diagram_click(*d, px, py, b.clicks)) return true;  // (a diagram tab's node: chosen, or a canvas's block taken hold of)
    pictures().tabs.mouse_down(*d->image, b, px, py);
    return true;
}

bool ImagesFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    const float px = m.x * frame_.density(), py = m.y * frame_.density();
    if (views_.plot_mouse_motion(px, py, (m.state & SDL_BUTTON_LMASK) != 0)) return true;
    if (panels_.diagram_drag(px, py)) return status_.redraw(), true;
    bool held = false;
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (held || !d.image || !ImageTabs::held(*d.image)) return;
        pictures().tabs.mouse_motion(*d.image, px, py);
        held = true;
    });
    if (held) {
        status_.redraw();
        return true;
    }
    // (Not held: an inspector's value under the mouse, on its bottom row.)
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (d.image && ImageTabs::is_data(*d.image) && pictures().tabs.hover(*d.image, px, py)) status_.redraw();
    });
    return false;
}

void ImagesFeature::mouse_up() {
    views_.plot_mouse_up();
    if (panels_.diagram_drop()) status_.redraw();
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (d.image) ImageTabs::mouse_up(*d.image);
    });
}

void ImagesFeature::copy() {
    Doc* d = docs_.front_doc();
    if (d && !d->image)  // (an SVG's text: its picture beside it)
        for (Doc* const o : docs_.open_docs())
            if (o->image && ImageTabs::source(*o->image) == d->id) {
                d = o;
                break;
            }
    if (!d || !d->image) return status_.notify("No picture in front (Preview beside the file shows an SVG's)");
    if (!pictures().tabs.copy(*d->image)) status_.notify("The picture is not read yet", 1);
}

// "Compare the picture with another…": the picture in front (or the file)
// and one chosen, in the inspector, in a tab beside it: A this one, B that.
void ImagesFeature::compare_pick() {
    const Doc* const d = docs_.front_doc();
    if (!d) return;
    std::string a = d->image ? ImageTabs::path(*d->image) : full_path(d->ed.path);
    if (a.empty() || (!d->image && !ImageTabs::is_picture_path(a) && !ImageTabs::is_data_path(a))) return status_.notify("Not a picture", 1);
    status_.ask_file("Compare " + a.substr(a.find_last_of('/') + 1) + " with", "", [this, a](const std::string& chosen) {
        if (chosen.empty()) return;
        const std::string b = full_path(chosen);
        Doc* nd = layout_.new_doc_in(input_.keys_split());
        nd->title = std::string(path_base(a)) + " \xE2\x87\x84 " + std::string(path_base(b));
        nd->read_only = true;
        nd->image = pictures().tabs.open_compare(a, b, std::string(path_base(a)), std::string(path_base(b)) == std::string(path_base(a)) ? "B" : std::string(path_base(b)));
        status_.redraw();
    });
}

// The image tab in front (the first there is), as the tests see it.
std::string ImagesFeature::dump() {
    std::string out;
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (out.empty() && d.image) out = pictures().tabs.dump(*d.image);
    });
    return out.empty() ? "no image tab" : out;
}

// Waits until every picture asked for has been read (40 s at most: one on
// another machine may wait for the connection).
void ImagesFeature::wait() {
    tasks_.settle_until([&] { return !busy(); }, 40'000);
}

}  // namespace blit

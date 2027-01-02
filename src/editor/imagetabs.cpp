// An image file in a tab of its own (imagetabs.hpp): the picture fitted to
// the tab (never made larger than it is), zoomed with + and - (Cmd too), a
// pinch or Cmd+wheel, moved by dragging it, the wheel, or the arrow keys; 0
// fits it again and 1 shows it at its own size. The row at the bottom says
// what it is. Its picture is the store's (picturestore.hpp); the tabs, their
// splits and the main loop are the app's (appimage.cpp).
#include "imagetabs.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <utility>

#include "amount.hpp"
#include "fnv.hpp"
#include "strutil.hpp"
#include "config.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "inspect.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "picture.h"
#include "picturepixels.hpp"
#include "picturestore.hpp"
#include "pngwrite.hpp"
#include "render.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

namespace {

std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }

}  // namespace

// An image file's tab.
struct ImageView {
    std::string path;
    double zoom = 0;            // pixels of the window to a pixel of the picture; 0: fitted to the tab
    double cx = 0.5, cy = 0.5;  // the point of the picture at the middle of the tab (0 to 1 across it)
    double per = 1;             // its pixels to a point: 100% is that size (a diagram blit drew at the display's density: its words' own)
    double least = 0;           // fitted, never made smaller than this much of 100% (a diagram's words kept readable): 0, as small as it takes
    std::optional<std::pair<double, double>> reveal;  // a point to have in view when it is next drawn
    u64 source = 0;             // the text tab this shows the picture of (an SVG's, Cmd+Shift+V), or 0
    std::string name;           // what its bottom row calls it, where that is not its file's name (a plot's title)
    // A picture blit drew for a view of its own (a schematic, the Sizes'
    // treemap, a package's pins): what its bottom row says of it in place
    // of a picture's size and kind, and the view's own keys in place of the
    // zoom's (ImageTabs::footer).
    std::string footer;
    std::vector<std::pair<std::string, std::string>> hints;
    // As drawn: where the picture may be, its size there, and the bottom row.
    int ax = 0, ay = 0, aw = 0, ah = 0;
    double scale = 1;
    int x = 0, y = 0, w = 0, h = 0;  // the tab
    float rect[4] = {};              // where all of the picture was drawn
    TextBox box;
    u64 key = 0;
    bool dragging = false;
    float mouse_x = -1, mouse_y = -1;  // the mouse, last it was over the tab (an ordinary picture's: the pixel under it)
    // The colour bars beside the picture (Inspect::scales), and the room kept
    // for each (cells: no less than it has had in this view, so that the
    // range on show, which goes by the room, settles).
    struct Bar {
        Inspect::Scale scale;
        int rect[4] = {};
    };
    std::vector<Bar> bars;
    u32 bar_cells[2] = {};
    // Read as data (the inspector), and its picture as the code below asks about one.
    std::shared_ptr<Inspect> data;
    PictureInfo data_info;
    float drag_x = 0, drag_y = 0;
};

namespace {

// The picture a view shows, as the code below asks about one: the store's,
// or the inspector's data as one (its size, what it is, whether it is read).
const PictureInfo* info_of(PictureStore& store, ImageView& v) {
    if (!v.data) return store.get(v.path);
    PictureInfo& p = v.data_info;
    const Inspect& in = *v.data;
    p.state = in.state() == Inspect::kReady ? PictureInfo::kReady : in.state() == Inspect::kFailed ? PictureInfo::kFailed : PictureInfo::kReading;
    if (in.state() == Inspect::kReady) {
        const TextureData& t = in.data();
        p.w = p.full_w = in.width(), p.h = p.full_h = in.height();
        p.kind = t.format;
    }
    p.error = in.error();
    return &p;
}

}  // namespace

// The pixels of a picture's file (or an SVG's drawing), read on a thread.
struct ImageTabs::PixelRead {
    std::string path;
    // The picture as the store had it when this was asked for.
    i64 stamp = 0;
    u64 bytes = 0;
    std::shared_ptr<const std::string> source;
    std::stop_source stop;
    std::atomic<bool> done{false};
    bool seen = false;  // (on the main thread: done, and drawn with)
    PicturePixels pixels;
    std::string why;
};

bool ImageTabs::is_picture_path(std::string_view path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos || path.find('/', dot) != std::string_view::npos) return false;
    std::string ext(path.substr(dot + 1));
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // (Not SVG: it is text, and opens as text; Cmd+Shift+V shows its picture
    // beside it, as it does a Markdown file's preview.)
    static const char* const kKinds[] = {"png", "jpg", "jpeg", "jpe", "gif", "bmp", "webp", "heic", "heif", "avif", "tif", "tiff", "ico", "icns", "tga", "psd", "jp2", "exr", "hdr", "apng"};
    return std::ranges::any_of(kKinds, [&](const char* k) { return ext == k; });
}

bool ImageTabs::is_svg_path(std::string_view path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos || path.size() - dot != 4) return false;
    std::string ext(path.substr(dot + 1));
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == "svg";
}

bool ImageTabs::is_data_path(const std::string& full) {
    if (texture_path(full)) return true;
    const size_t dot = full.find_last_of('.');
    if (dot == std::string::npos || full.size() - dot != 4 || is_remote(full)) return false;
    std::string ext = full.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string head;
    return ext == "png" && fs_read(full, &head, 26) && texture_png_deep(head);
}

ImageTabs::ImageTabs(Host& host, PictureStore& store, Renderer& gpu) : host_(host), store_(store), gpu_(gpu) {}

ImageTabs::~ImageTabs() {
    if (pixels_) pixels_->stop.request_stop();
    for (const std::shared_ptr<InspectTiles>& t : tiles_) t->drop(gpu_);
}

std::shared_ptr<ImageView> ImageTabs::open_data(const std::string& full) {
    auto v = std::make_shared<ImageView>();
    v->path = full;
    v->data = std::make_shared<Inspect>(full);
    inspects_.push_back(v->data);
    tiles_.push_back(v->data->tiles());
    return v;
}

std::shared_ptr<ImageView> ImageTabs::open_remote(const std::string& overview, InspectRemote remote) {
    auto v = std::make_shared<ImageView>();
    v->path = overview;
    v->data = std::make_shared<Inspect>(overview, std::move(remote));
    inspects_.push_back(v->data);
    tiles_.push_back(v->data->tiles());
    return v;
}

bool ImageTabs::is_data(const ImageView& v) { return v.data != nullptr; }
const Inspect* ImageTabs::inspect(const ImageView& v) { return v.data.get(); }

std::shared_ptr<ImageView> ImageTabs::open_compare(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) {
    auto v = open_data({});
    v->path = b.empty() ? a : b;
    if (!a.empty() && !b.empty()) v->data->compare(a, b, name_a, name_b);
    return v;
}

void ImageTabs::compare(ImageView& v, const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) {
    if (!v.data) return;
    v.data->compare(a, b, name_a, name_b);
    v.key = 0;
}

void ImageTabs::beside(ImageView& v) {
    if (v.data) v.data->beside();
    v.key = 0;
}

void ImageTabs::compare_failed(ImageView& v, const std::string& why) {
    if (!v.data) return;
    v.data->failed(why);
    v.key = 0;
}

void ImageTabs::alone(ImageView& v, const std::string& full) {
    if (!v.data) return;
    v.path = full;
    v.data->alone(full);
    v.key = 0;
}

bool ImageTabs::sync() {
    bool any = false;
    std::erase_if(inspects_, [](const std::weak_ptr<Inspect>& w) { return w.expired(); });
    for (const std::weak_ptr<Inspect>& w : inspects_)
        if (const std::shared_ptr<Inspect> i = w.lock()) any = i->sync() || any;
    if (pixels_ && !pixels_->seen && pixels_->done.load(std::memory_order_acquire)) pixels_->seen = true, any = true;
    return any;
}

bool ImageTabs::busy() const {
    if (pixels_ && !pixels_->seen) return true;
    return std::ranges::any_of(inspects_, [](const std::weak_ptr<Inspect>& w) {
        const std::shared_ptr<Inspect> i = w.lock();
        return i && i->busy();
    });
}

void ImageTabs::recheck() {
    for (const std::weak_ptr<Inspect>& w : inspects_)
        if (const std::shared_ptr<Inspect> i = w.lock(); i && !is_remote(i->path()) && static_cast<u64>(file_stamp(i->path())) != i->stamp()) i->reread();
}

std::shared_ptr<ImageView> ImageTabs::open(const std::string& full, u64 source) {
    auto v = std::make_shared<ImageView>();
    v->path = full;
    v->source = source;
    store_.get(full);
    return v;
}

const std::string& ImageTabs::path(const ImageView& v) { return v.path; }
void ImageTabs::repoint(ImageView& v, const std::string& full) {
    v.path = full;
    v.key = 0;  // (its bottom row made again)
}
void ImageTabs::name(ImageView& v, std::string name) { v.name = std::move(name); }

void ImageTabs::center(ImageView& v, double fx, double fy, double zoom) {
    v.cx = std::clamp(fx, 0.0, 1.0), v.cy = std::clamp(fy, 0.0, 1.0);
    if (v.scale < zoom) v.zoom = zoom;
    else if (v.zoom == 0) v.zoom = v.scale;  // (fitted, but readable: kept at that scale, so that it can be centred)
}

void ImageTabs::drawn(ImageView& v, double per, double least) {
    if (v.least == 0) v.cx = v.cy = 0;  // (the first time: one larger than the tab shown from its top left, where its heading is)
    v.per = per > 0 ? per : 1, v.least = least;
}

void ImageTabs::resized(ImageView& v, int was_w, int was_h, int w, int h, double dx, double dy) {
    if (w <= 0 || h <= 0) return;
    v.cx = (v.cx * was_w + dx) / w;
    v.cy = (v.cy * was_h + dy) / h;
}

void ImageTabs::reveal(ImageView& v, double fx, double fy) { v.reveal = {std::clamp(fx, 0.0, 1.0), std::clamp(fy, 0.0, 1.0)}; }

void ImageTabs::footer(ImageView& v, std::string info, std::vector<std::pair<std::string, std::string>> hints) {
    if (v.footer == info && v.hints == hints) return;
    v.footer = std::move(info), v.hints = std::move(hints);
    v.key = 0;  // (its bottom row made again)
}

u64 ImageTabs::source(const ImageView& v) { return v.source; }

namespace {

// The scale that fits the picture into the area, never larger than one
// pixel of it to a point.
// The scale that fits the picture into the area. One that is small (an
// icon, pixel art) is drawn larger by whole steps, so that its pixels stay
// sharp squares, until it takes about half the room; one larger than the
// room is made smaller to fit.
double fit_scale(const PictureInfo& p, int aw, int ah, double density) {
    if (p.full_w <= 0 || p.full_h <= 0) return 1;
    const double fit = std::min(static_cast<double>(aw) / p.full_w, static_cast<double>(ah) / p.full_h);
    if (fit < density) return fit;
    const double half = std::min(aw / 2.0 / p.full_w, ah / 2.0 / p.full_h);
    return density * std::max(1.0, std::floor(half / density));
}

// The middle kept where the picture still covers the area (or in the middle, where it does not).
void keep_in(ImageView& v, const PictureInfo& p, double scale) {
    const double w = p.full_w * scale, h = p.full_h * scale;
    v.cx = w <= v.aw ? 0.5 : std::clamp(v.cx, v.aw / (2 * w), 1 - v.aw / (2 * w));
    v.cy = h <= v.ah ? 0.5 : std::clamp(v.cy, v.ah / (2 * h), 1 - v.ah / (2 * h));
}

// Zoomed by `by`, the point of the picture at (px, py) in the window staying where it is.
void zoom_at(ImageView& v, const PictureInfo& p, double by, double px, double py) {
    if (p.full_w <= 0 || p.full_h <= 0) return;
    const double now = v.scale, next = std::clamp(now * by, 0.01, 64.0);
    const double mx = v.ax + v.aw / 2.0, my = v.ay + v.ah / 2.0;
    const double u = v.cx + (px - mx) / (p.full_w * now), w = v.cy + (py - my) / (p.full_h * now);
    v.cx = u - (px - mx) / (p.full_w * next);
    v.cy = w - (py - my) / (p.full_h * next);
    v.zoom = next;
    v.scale = next;
    keep_in(v, p, next);
}

// The picture's pixel under the mouse, as last drawn (false: none).
bool pixel_at(const ImageView& v, const PictureInfo& p, int* x, int* y) {
    if (v.scale <= 0 || v.rect[2] <= v.rect[0] || v.mouse_x < v.ax || v.mouse_y < v.ay || v.mouse_x >= v.ax + v.aw || v.mouse_y >= v.ay + v.ah) return false;
    *x = static_cast<int>(std::floor((v.mouse_x - v.rect[0]) / v.scale)), *y = static_cast<int>(std::floor((v.mouse_y - v.rect[1]) / v.scale));
    return *x >= 0 && *y >= 0 && *x < p.full_w && *y < p.full_h;
}

// A colour bar: two cells wide, a cell from the picture, its ends' values beyond it.
constexpr u32 kBarGap = 1, kBarWide = 2;

std::string bar_number(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", static_cast<double>(v));
    return b;
}

u32 bar_cells(const Inspect::Scale& s) { return kBarGap + kBarWide + 1 + static_cast<u32>(std::max(bar_number(s.lo).size(), bar_number(s.hi).size())); }

// The bars placed beside what is seen of the picture, one on its right, or
// A's on its left and B's on its right: as tall as it, six rows at least.
void place_bars(ImageView& v, const std::vector<Inspect::Scale>& scales, int cw, int ch, int pad_x) {
    v.bars.clear();
    const int x0 = std::max(v.ax, static_cast<int>(v.rect[0])), x1 = std::min(v.ax + v.aw, static_cast<int>(v.rect[2]));
    int y0 = std::max(v.ay, static_cast<int>(v.rect[1])), y1 = std::min(v.ay + v.ah, static_cast<int>(v.rect[3]));
    if (const int least = std::min(6 * ch, v.ah); y1 - y0 < least) y0 = std::clamp((y0 + y1 - least) / 2, v.ay, v.ay + v.ah - least), y1 = y0 + least;
    const int left = v.x + pad_x;
    for (size_t i = 0; i < scales.size() && i < 2; ++i) {
        const bool before = scales.size() > 1 && i == 0;
        const int col = before ? (x0 - left) / cw - static_cast<int>(kBarGap + kBarWide) : (x1 - left + cw - 1) / cw + static_cast<int>(kBarGap);
        v.bars.push_back({scales[i], {left + col * cw, y0, left + (col + static_cast<int>(kBarWide)) * cw, y1}});
    }
}

}  // namespace

// The pixel under the mouse in an ordinary picture, in words: its place at
// once, its values once the picture's own pixels are read.
std::string ImageTabs::under(ImageView& v, const PictureInfo& p) {
    int x = 0, y = 0;
    if (v.data || !v.footer.empty() || !v.hints.empty() || p.state != PictureInfo::kReady || !pixel_at(v, p, &x, &y)) return {};
    if (p.made) return p.pixels ? picture_pixel_of(p.pixels->data(), p.w, p.h, x, y) : std::string();
    if (!pixels_ || pixels_->path != v.path || pixels_->stamp != p.stamp || pixels_->bytes != p.bytes || pixels_->source != p.source) {
        if (pixels_) pixels_->stop.request_stop();
        pixels_ = std::make_shared<PixelRead>();
        pixels_->path = v.path, pixels_->stamp = p.stamp, pixels_->bytes = p.bytes, pixels_->source = p.source;
        thread_start([r = pixels_, w = p.full_w, h = p.full_h, frames = p.frame_gpu.size() > 1] {
            std::string bytes;
            if (r->source) picture_pixels(*r->source, w, h, false, &r->pixels, &r->why);
            else if (PictureStore::read_file(r->path, &bytes, &r->why, r->stop.get_token())) picture_pixels(bytes, w, h, frames, &r->pixels, &r->why);
            r->done.store(true, std::memory_order_release);
            post_wake(Wake::kPicture);
        }).detach();
    }
    const std::string at = std::to_string(x) + "," + std::to_string(y);
    if (!pixels_->seen) return at;
    const std::string said = picture_pixel(pixels_->pixels, x, y, static_cast<int>(p.frame));
    return !said.empty() ? said : pixels_->why.empty() ? at : at + "  (its values were not read: " + pixels_->why + ")";
}

void ImageTabs::layout(std::span<const Placed> on_show, FrameDesc& fd, u64 frame) {
    const TabLooks tl = host_.looks();
    Font& font = *tl.font;
    const Theme& theme = *tl.theme;
    const double density = tl.density;
    const int cw = font.cell_w(), ch = font.cell_h();
    const ThemeColors& tc = *tl.colours;
    std::erase_if(tiles_, [&](const std::shared_ptr<InspectTiles>& t) {  // (an inspector gone: its textures let go of)
        if (t.use_count() > 1) return false;
        t->drop(gpu_);
        return true;
    });
    if (pixels_ && std::ranges::none_of(on_show, [&](const Placed& at) { return !at.view->data && at.view->path == pixels_->path; })) {  // (its tab gone, or behind another: its pixels let go of)
        pixels_->stop.request_stop();
        pixels_.reset();
    }
    for (const Placed& at : on_show) {
        if (fd.popup_count >= std::size(fd.popups)) continue;
        ImageView& v = *at.view;
        const int x = at.x, y = at.y, w = at.w, h = at.h;
        if (w < cw * 4 || h < ch * 3) continue;
        v.x = x, v.y = y, v.w = w, v.h = h;
        const u32 cols = static_cast<u32>(w / cw), rows = static_cast<u32>(h / ch);
        const int pad_x = (w - static_cast<int>(cols) * cw) / 2, pad_y = (h - static_cast<int>(rows) * ch) / 2;
        // The picture's room: all but the bottom row, a little in from the edges.
        const int margin = std::max(cw, static_cast<int>(8 * density));
        v.ax = x + margin, v.ay = y + margin;
        v.aw = std::max(1, w - 2 * margin), v.ah = std::max(1, h - pad_y - ch - 2 * margin);
        const PictureInfo* p = info_of(store_, v);
        // (A colour bar's room beside it, in a tab wide enough for both.)
        std::vector<Inspect::Scale> scales;
        if (v.data && p->state == PictureInfo::kReady) scales = v.data->scales();
        if (!scales.empty()) {
            u32 room = 0;
            for (size_t i = 0; i < scales.size(); ++i) room += v.bar_cells[i] = std::max(v.bar_cells[i], bar_cells(scales[i]));
            if (cols < 2 * room + 8 || rows < 8) scales.clear();
            else v.aw -= static_cast<int>(room) * cw, v.ax += scales.size() > 1 ? static_cast<int>(v.bar_cells[0]) * cw : 0;
        }
        u32 image = 0;
        if (p->state == PictureInfo::kReady) {
            v.scale = v.zoom > 0 ? v.zoom : std::clamp(fit_scale(*p, v.aw, v.ah, density), v.least * density / v.per, v.least > 0 ? density / v.per : 64.0);  // (one blit drew: no larger than its own size)
            keep_in(v, *p, v.scale);
            if (const auto to = std::exchange(v.reveal, std::nullopt)) {
                const bool seen = std::abs(to->first - v.cx) * p->full_w * v.scale < v.aw * 0.4 && std::abs(to->second - v.cy) * p->full_h * v.scale < v.ah * 0.4;
                if (!seen) v.cx = to->first, v.cy = to->second, keep_in(v, *p, v.scale);
            }
            const double pw = p->full_w * v.scale, ph = p->full_h * v.scale;
            const double left = std::round(v.ax + v.aw / 2.0 - v.cx * pw), top = std::round(v.ay + v.ah / 2.0 - v.cy * ph);
            v.rect[0] = static_cast<float>(left), v.rect[1] = static_cast<float>(top);
            v.rect[2] = static_cast<float>(std::round(left + pw)), v.rect[3] = static_cast<float>(std::round(top + ph));
            if (!v.data && fd.picture_count < std::size(fd.pictures)) image = store_.gpu(v.path, pw, ph, frame);  // (first: the row says a pixel of the frame that is drawn)
        }
        place_bars(v, scales, cw, ch, pad_x);
        // The bottom row: what it is, how large, how far zoomed, and the keys
        // (made again only when one of those changes).
        const int percent = static_cast<int>(std::lround(v.scale * v.per / density * 100));
        u64 key = kFnvStart;
        auto mix = [&](u64 k) { key = fnv1a_step(key, k); };
        mix(cols), mix(rows), mix(font.generation()), mix(p->state), mix(p->gpu), mix(static_cast<u64>(percent)), mix(std::hash<std::string>{}(v.name));
        // (written again at another size: read before a frame said Reading, the rest can be as it was)
        mix(static_cast<u64>(p->full_w)), mix(static_cast<u64>(p->full_h)), mix(p->bytes), mix(static_cast<u64>(p->frames)), mix(std::hash<std::string>{}(p->kind));
        std::string under = this->under(v, *p);  // (the pixel under the mouse)
        mix(std::hash<std::string>{}(under));
        for (const ImageView::Bar& bar : v.bars) {
            for (const int n : bar.rect) mix(static_cast<u64>(n));
            mix(std::bit_cast<u32>(bar.scale.lo)), mix(std::bit_cast<u32>(bar.scale.hi));
        }
        if (v.data && p->state == PictureInfo::kReady) {
            under = v.data->under();
            mix(std::hash<std::string>{}(under + "|" + v.data->status() + "|" + v.data->figures() + "|" + p->error)), mix(static_cast<u64>(v.data->data().channels));
        }
        if (key != v.key) {
            v.key = key;
            std::string info, keys;
            u32 info_ink = kInkMuted;
            if (p->state == PictureInfo::kReading) {
                info = "Reading…";
            } else if (p->state == PictureInfo::kFailed) {
                info = "Cannot show it: " + p->error;
                info_ink = kInkDiagnostic;
            } else if (v.data) {
                // (the most wanted first: what does not fit is left off the end)
                const int chans = v.data->data().channels;
                info = std::to_string(p->full_w) + " × " + std::to_string(p->full_h) + (chans > 1 ? " × " + std::to_string(chans) : std::string());
                if (!under.empty()) info += "   " + under;  // ("x,y   R … G … B …")
                info += "   " + v.data->status();
                if (const std::string f = v.data->figures(); !f.empty()) info += "   " + f;
                info += "   " + std::to_string(percent) + "%   " + p->kind;
                if (!p->error.empty()) info = p->error + "   " + info, info_ink = kInkDiagnostic;
                keys = "c";
            } else if (!v.footer.empty() || !v.hints.empty()) {  // (a view's own words, and its zoom)
                info = v.footer + (v.footer.empty() ? "" : "   ") + std::to_string(percent) + "%";
                keys = "own";
            } else {
                info = p->kind + "   " + std::to_string(p->full_w) + " × " + std::to_string(p->full_h);
                if (!under.empty()) info += "   " + under;
                info += "   " + size_text(p->bytes);
                if (p->frame_gpu.size() > 1) info += "   " + std::to_string(p->frames) + " frames";
                else if (p->frames > 1) info += "   " + std::to_string(p->frames) + " pictures, the first shown";
                info += "   " + std::to_string(percent) + "%";
                keys = "1";
            }
            v.box.resize(cols, rows);
            const u32 r = rows - 1;
            // (From the text edge, as every bar: the name, what it is, and on the right the keys.)
            const u32 edge = static_cast<u32>(std::max(1, (tl.look.edge - pad_x + cw - 1) / cw));
            u32 c = put(v.box, font, r, edge, v.name.empty() ? leaf_of(v.path) : v.name, ink::kStrong);
            // (what it is, as much of it as fits, a part at a time: not cut off at the tab's edge)
            auto cells = [](const std::string& t) { return static_cast<u32>(std::count_if(t.begin(), t.end(), [](char b) { return (b & 0xC0) != 0x80; })); };
            while (c + 3 + cells(info) + edge > cols) {
                const size_t gap = info.rfind("   ");
                if (gap == std::string::npos) break;
                info.resize(gap);
            }
            if (const u32 room = cols > c + 3 + edge ? cols - c - 3 - edge : 0; cells(info) > room) {  // (one part, still too long: cut, an ellipsis at its end)
                size_t cut = 0;
                for (u32 n = 0; cut < info.size() && n + 1 < room; ++n) {
                    ++cut;
                    while (cut < info.size() && (static_cast<unsigned char>(info[cut]) & 0xC0) == 0x80) ++cut;
                }
                info = room ? info.substr(0, cut) + "\xE2\x80\xA6" : std::string();
            }
            c = v.box.put(font, r, c + 3, info, info_ink);
            static constexpr Hint kHints[] = {{"+ -", "zoom"}, {"0", "fit"}, {"1", "actual size"}, {"y", "copy"}};
            static constexpr Hint kDataHints[] = {{"c", "channel"}, {"e E", "exposure"}, {"r", "range"}, {"m", "map"}, {"y", "copy"}};
            static constexpr Hint kCompareHints[] = {{"f", "flip"}, {"d", "difference"}, {"w", "swipe"}, {"b", "beside"}, {"t", "threshold"}};
            if (v.data && v.data->comparing()) {
                const u32 kw = hints_width(kCompareHints, font);
                if (!keys.empty() && c + 3 + kw + edge < cols) put_hints(v.box, font, r, cols - edge - kw, kCompareHints);
            } else if (v.data) {
                const u32 kw = hints_width(kDataHints, font);
                if (!keys.empty() && c + 3 + kw + edge < cols) put_hints(v.box, font, r, cols - edge - kw, kDataHints);
            } else if (keys == "own") {  // (the view's keys, as many as fit)
                std::vector<Hint> own;
                for (const auto& [k, what] : v.hints) own.emplace_back(k, what);
                const u32 room = cols > c + 3 + edge ? cols - c - 3 - edge : 0;
                const std::vector<Hint> fit = fit_hints(own, room, font);
                const u32 kw = hints_width(fit, font);
                if (!fit.empty() && c + 3 + kw + edge <= cols) put_hints(v.box, font, r, cols - edge - kw, fit);
            } else {
                const u32 kw = hints_width(kHints, font);
                if (!keys.empty() && c + 3 + kw + edge < cols) put_hints(v.box, font, r, cols - edge - kw, kHints);
            }
            // (A colour bar's ends, each level with its end of the bar.)
            for (size_t i = 0; i < v.bars.size(); ++i) {
                const ImageView::Bar& bar = v.bars[i];
                const int from = y + pad_y;
                const auto row_of = [&](double down) { return static_cast<u32>(std::clamp(static_cast<int>(std::lround(down / ch)), 0, static_cast<int>(rows) - 2)); };
                const u32 top_row = row_of(bar.rect[1] - from), low_row = row_of(bar.rect[3] - from - ch);
                const u32 first = static_cast<u32>((bar.rect[0] - x - pad_x) / cw);
                const bool before = v.bars.size() > 1 && i == 0;
                for (const auto& [row, value] : {std::pair(top_row, bar.scale.hi), std::pair(low_row, bar.scale.lo)}) {
                    const std::string said = bar_number(value);
                    v.box.put(font, row, before ? first - 1 - std::min(first - 1, static_cast<u32>(said.size())) : first + kBarWide + 1, said, kInkMuted);
                }
            }
        }
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = x, q.y = y, q.w = w, q.h = h;
        q.pad_x = pad_x, q.pad_y = pad_y;
        q.cols = v.box.cols, q.rows = v.box.rows;
        q.cells = v.box.cells.data();
        q.border_px = 0;
        q.bg = theme.bg;
        if (p->state != PictureInfo::kReady || fd.picture_count >= std::size(fd.pictures)) continue;
        if (v.data) {  // the inspector's tiles (inspect.cpp), a checkerboard behind what an alpha makes see-through
            const int clip[4] = {v.ax, v.ay, v.ax + v.aw, v.ay + v.ah};
            const u32 first = fd.picture_count;
            v.data->draw(gpu_, fd, v.scale, static_cast<double>(v.rect[0]), static_cast<double>(v.rect[1]), clip, fd.popup_count, frame);
            for (u32 i = first; i < fd.picture_count; ++i) {
                PictureDraw& d = fd.pictures[i];
                if (!d.clear) continue;
                d.checker = std::round(8 * density);
                for (int c = 0; c < 3; ++c) {
                    const float fg = c == 0 ? tc.foreground.r : c == 1 ? tc.foreground.g : tc.foreground.b;
                    d.check_a[c] = theme.bg[c] + (fg - theme.bg[c]) * 0.08f;
                    d.check_b[c] = theme.bg[c] + (fg - theme.bg[c]) * 0.18f;
                }
                d.check_a[3] = d.check_b[3] = 1;
            }
            for (size_t i = 0; i < v.bars.size(); ++i) v.data->draw_scale(gpu_, fd, v.bars[i].scale, i, v.bars[i].rect, fd.popup_count);
            continue;
        }
        PictureDraw& d = fd.pictures[fd.picture_count++];
        d = PictureDraw{};
        d.image = image;
        std::copy(v.rect, v.rect + 4, d.rect);
        d.clip[0] = v.ax, d.clip[1] = v.ay, d.clip[2] = v.ax + v.aw, d.clip[3] = v.ay + v.ah;
        d.after = fd.popup_count;
        d.sharp = !p->vector && p->full_w * v.scale / p->w >= 3;
        d.clear = p->clear;
        if (p->clear) {  // (a checkerboard behind what is see-through)
            d.checker = std::round(8 * density);
            for (int c = 0; c < 3; ++c) {
                const float fg = c == 0 ? tc.foreground.r : c == 1 ? tc.foreground.g : tc.foreground.b;
                d.check_a[c] = theme.bg[c] + (fg - theme.bg[c]) * 0.08f;  // (two tones far enough apart that the picture's edge shows)
                d.check_b[c] = theme.bg[c] + (fg - theme.bg[c]) * 0.18f;
            }
            d.check_a[3] = d.check_b[3] = 1;
        }
    }
}

bool ImageTabs::hit(const ImageView& v, int px, int py) { return px >= v.x && py >= v.y && px < v.x + v.w && py < v.y + v.h; }

bool ImageTabs::key(ImageView& v, const SDL_KeyboardEvent& k) {
    // (The editor's key with these is still the picture's: Cmd on a Mac, Ctrl elsewhere.)
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) & ~kPrimaryMod) return false;
    const PictureInfo* p = info_of(store_, v);
    if (p->state != PictureInfo::kReady) return false;
    const bool cmd = (k.mod & kPrimaryMod) != 0;
    if (v.data && !cmd && k.key == SDLK_T && v.data->can_threshold()) {  // the threshold: typed (t again: A)
        if (v.data->show() == Inspect::kThreshold) {
            v.data->unset_threshold();
            v.key = 0;
            return true;
        }
        std::weak_ptr<Inspect> w = v.data;
        host_.ask("Mark the pixels that differ by more than", "", [w](const std::string& typed) -> std::string {
            char* end = nullptr;
            const float t = std::strtof(typed.c_str(), &end);
            if (end == typed.c_str()) return typed.empty() ? std::string() : "Not a number: " + typed;
            if (const std::shared_ptr<Inspect> in = w.lock()) in->set_threshold(t);
            return {};
        });
        return true;
    }
    if (v.data && !cmd && v.data->key(k.key, (k.mod & SDL_KMOD_SHIFT) != 0)) {
        v.key = 0;  // (its bottom row made again)
        v.bar_cells[0] = v.bar_cells[1] = 0;
        return true;
    }
    if (!(k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT)) && (cmd ? k.key == SDLK_C : k.key == SDLK_Y)) return copy(v);
    const double mx = v.ax + v.aw / 2.0, my = v.ay + v.ah / 2.0;
    const double step_x = std::max(1.0, v.aw * 0.1) / (p->full_w * v.scale), step_y = std::max(1.0, v.ah * 0.1) / (p->full_h * v.scale);
    switch (k.key) {
        case SDLK_EQUALS:
        case SDLK_PLUS:
        case SDLK_KP_PLUS: zoom_at(v, *p, 1.25, mx, my); break;
        case SDLK_MINUS:
        case SDLK_KP_MINUS: zoom_at(v, *p, 0.8, mx, my); break;
        case SDLK_0:
        case SDLK_KP_0: v.zoom = 0, v.cx = v.cy = 0.5; break;
        case SDLK_1:
        case SDLK_KP_1:
            if (cmd) return false;
            zoom_at(v, *p, host_.looks().density / v.per / v.scale, mx, my);
            break;
        default:
            if (cmd) return false;
            switch (k.key) {
                case SDLK_LEFT:
                case SDLK_H: v.cx -= step_x; break;
                case SDLK_RIGHT:
                case SDLK_L: v.cx += step_x; break;
                case SDLK_UP:
                case SDLK_K: v.cy -= step_y; break;
                case SDLK_DOWN:
                case SDLK_J: v.cy += step_y; break;
                default: return false;
            }
            keep_in(v, *p, v.scale);
    }
    return true;  // (a key's text is not typed after it)
}

namespace {

constexpr int kCopySide = 8192;  // (a larger picture is copied smaller)

// A file's bytes that can be on the clipboard as they are: a PNG of one picture (an animated one has an acTL chunk before its pixels).
bool one_png(const std::string& bytes) {
    return bytes.starts_with("\x89PNG\r\n\x1a\n") && std::string_view(bytes).substr(0, bytes.find("IDAT")).find("acTL") == std::string_view::npos;
}

bool packed(const u8* rgba, int w, int h, PictureCopy* out) {
    out->w = w, out->h = h, out->png = png_write(rgba, w, h);
    if (out->png.empty()) out->why = "it could not be packed as a PNG";
    return !out->png.empty();
}

}  // namespace

bool ImageTabs::copy(ImageView& v) {
    const PictureInfo* p = info_of(store_, v);
    if (p->state != PictureInfo::kReady) return false;
    if (v.data) {
        host_.copy([whole = v.data->whole()](std::stop_token, PictureCopy* out) {
            std::vector<u8> rgba;
            int w = 0, h = 0;
            whole(&rgba, &w, &h);
            return packed(rgba.data(), w, h, out);
        });
        return true;
    }
    if (p->made && p->pixels) {
        host_.copy([px = p->pixels, w = p->w, h = p->h](std::stop_token, PictureCopy* out) { return packed(px->data(), w, h, out); });
        return true;
    }
    // (An SVG: as large as it is on show, and no smaller than its own size.)
    const double k = p->vector ? std::min(std::max(1.0, v.scale), static_cast<double>(kCopySide) / std::max({1, p->full_w, p->full_h})) : 0;
    const int w = std::max(1, static_cast<int>(std::lround(p->full_w * k))), h = std::max(1, static_cast<int>(std::lround(p->full_h * k)));
    host_.copy([path = v.path, source = p->vector ? p->source : nullptr, w, h](std::stop_token stop, PictureCopy* out) {
        BlitPicture pic{};
        char err[200] = "";
        if (source) {
            if (!blit_picture_draw(source->data(), source->size(), w, h, &pic, err, sizeof err)) return out->why = err, false;
        } else {
            std::string bytes;
            if (!PictureStore::read_file(path, &bytes, &out->why, stop)) return false;
            if (!blit_picture_read(bytes.data(), bytes.size(), kCopySide, &pic, err, sizeof err)) return out->why = err, false;
            if (one_png(bytes) && pic.w == pic.full_w && pic.h == pic.full_h) {
                out->w = pic.w, out->h = pic.h, out->png = std::move(bytes);
                blit_picture_free(&pic);
                return true;
            }
        }
        const bool ok = packed(pic.rgba, pic.w, pic.h, out);
        blit_picture_free(&pic);
        return ok;
    });
    return true;
}

// The wheel moves a zoomed picture; with Cmd (or Ctrl), it zooms, about the mouse.
void ImageTabs::wheel(ImageView& v, const SDL_MouseWheelEvent& w, float mx, float my, SDL_Keymod mod) {
    const PictureInfo* p = info_of(store_, v);
    if (p->state != PictureInfo::kReady) return;
    if (mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) {
        zoom_at(v, *p, std::pow(1.1, w.y), mx, my);
    } else {
        // (As the text scrolls: a touchpad's fractions 10 points a unit, a wheel's notches some lines.)
        const bool precise = w.y != std::floor(w.y) || w.x != std::floor(w.x);
        const TabLooks tl = host_.looks();
        const double step = precise ? 10.0 * tl.scale : host_.scroll_lines() * tl.font->cell_h();
        v.cx += w.x * step / (p->full_w * v.scale);
        v.cy -= w.y * step / (p->full_h * v.scale);
        keep_in(v, *p, v.scale);
    }
}

void ImageTabs::pinch(ImageView& v, float by, float mx, float my) {
    const PictureInfo* p = info_of(store_, v);
    if (p->state == PictureInfo::kReady && by > 0) zoom_at(v, *p, by, mx, my);
}

// A click (the tab given the keyboard: the app's to do) starts a drag that
// moves the picture; two clicks switch between fitted and its own size.
void ImageTabs::mouse_down(ImageView& v, const SDL_MouseButtonEvent& b, float px, float py) {
    if (b.button != SDL_BUTTON_LEFT) return;
    const PictureInfo* p = info_of(store_, v);
    if (p->state != PictureInfo::kReady) return;
    if (b.clicks == 2) {
        if (v.zoom > 0) v.zoom = 0, v.cx = v.cy = 0.5;
        else zoom_at(v, *p, host_.looks().density / v.per / v.scale, px, py);
        return;
    }
    v.dragging = true;
    v.drag_x = px, v.drag_y = py;
}

bool ImageTabs::held(const ImageView& v) { return v.dragging; }

bool ImageTabs::picture_at(const ImageView& v, float px, float py, double* ix, double* iy) {
    if (v.scale <= 0 || v.rect[2] <= v.rect[0]) return false;
    *ix = (px - v.rect[0]) / v.scale, *iy = (py - v.rect[1]) / v.scale;
    return true;
}

bool ImageTabs::window_at(const ImageView& v, double ix, double iy, float* px, float* py) {
    if (v.scale <= 0 || v.rect[2] <= v.rect[0]) return false;
    *px = static_cast<float>(v.rect[0] + ix * v.scale), *py = static_cast<float>(v.rect[1] + iy * v.scale);
    return true;
}

bool ImageTabs::hover(ImageView& v, float px, float py) {
    if (!v.data) {
        const PictureInfo* p = store_.get(v.path);
        if (p->state != PictureInfo::kReady || !v.footer.empty() || !v.hints.empty()) return false;
        int was_x = 0, was_y = 0, x = 0, y = 0;
        const bool was = pixel_at(v, *p, &was_x, &was_y);
        v.mouse_x = px, v.mouse_y = py;
        const bool on = pixel_at(v, *p, &x, &y);
        return on != was || (on && (x != was_x || y != was_y));
    }
    if (v.data->state() != Inspect::kReady || v.scale <= 0) return false;
    int x = static_cast<int>(std::floor((px - v.rect[0]) / v.scale)), y = static_cast<int>(std::floor((py - v.rect[1]) / v.scale));
    if (x < 0 || y < 0 || x >= v.data->width() || y >= v.data->height() || px < v.ax || py < v.ay || px >= v.ax + v.aw || py >= v.ay + v.ah) x = y = -1;
    const int was_x = v.data->hover_x, was_y = v.data->hover_y;
    v.data->hover_at(x, y);
    return v.data->hover_x != was_x || v.data->hover_y != was_y || v.data->show() == Inspect::kSide;
}

void ImageTabs::mouse_motion(ImageView& v, float px, float py) {
    const PictureInfo* p = info_of(store_, v);
    if (p->state == PictureInfo::kReady) {
        v.cx -= (px - v.drag_x) / (p->full_w * v.scale);
        v.cy -= (py - v.drag_y) / (p->full_h * v.scale);
        keep_in(v, *p, v.scale);
    }
    v.drag_x = px, v.drag_y = py;
    v.mouse_x = px, v.mouse_y = py;
}

void ImageTabs::mouse_up(ImageView& v) { v.dragging = false; }

// An image tab (the first in front), as the tests see it.
std::string ImageTabs::dump(ImageView& v, const std::string& what) {
    if (what == "under") {
        const std::string said = v.data ? v.data->under() : under(v, *store_.get(v.path));
        return said.empty() ? "nothing under the mouse" : said;
    }
    if (what == "bar") {
        std::string out;
        for (const ImageView::Bar& bar : v.bars) {
            out += (out.empty() ? "" : " | ") + bar_number(bar.scale.lo) + " … " + bar_number(bar.scale.hi) + " at ";
            for (size_t i = 0; i < 4; ++i) out += (i ? "," : "") + std::to_string(bar.rect[i]);
        }
        return out.empty() ? "no bar" : out;
    }
    const double density = host_.looks().density;
    if (v.data) {
        char b[160];
        std::snprintf(b, sizeof b, " zoom %d%% middle %.2f,%.2f at %d,%d,%d,%d", static_cast<int>(std::lround(v.scale * v.per / density * 100)), v.cx, v.cy, static_cast<int>(v.rect[0]),
                      static_cast<int>(v.rect[1]), static_cast<int>(v.rect[2]), static_cast<int>(v.rect[3]));
        return leaf_of(v.path) + ": inspect " + v.data->dump() + (v.data->state() == Inspect::kReady ? b : "");
    }
    const PictureInfo* p = store_.get(v.path);
    if (p->state == PictureInfo::kReading) return leaf_of(v.path) + ": reading";
    if (p->state == PictureInfo::kFailed) return leaf_of(v.path) + ": failed (" + p->error + ")";
    char b[320], anim[96] = "";
    if (p->frame_gpu.size() > 1)
        std::snprintf(anim, sizeof anim, " frame %u of %zu%s", p->frame + 1, p->frame_gpu.size(), p->finished ? " (played)" : p->frame_due_ns ? " playing" : "");
    std::snprintf(b, sizeof b, "ready %s %dx%d read %dx%d%s%s zoom %d%% middle %.2f,%.2f at %d,%d,%d,%d", p->kind.c_str(), p->full_w, p->full_h, p->w, p->h, p->clear ? " clear" : "", anim,
                  static_cast<int>(std::lround(v.scale * v.per / density * 100)), v.cx, v.cy, static_cast<int>(v.rect[0]), static_cast<int>(v.rect[1]), static_cast<int>(v.rect[2]),
                  static_cast<int>(v.rect[3]));
    return leaf_of(v.path) + ": " + b;
}

}  // namespace blit

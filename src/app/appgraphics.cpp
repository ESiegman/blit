// Graphics captures as RenderDoc writes them (.rdc, or its XML export), with
// no GPU: a Capture tab of the frame's draws in their passes and the
// resources, and a State tab beside it of the draw, or the resource, the
// cursor is on. Keys, in both tabs:
//
//   Enter         a resource: shown in the State tab; an event: gone to in
//                 the Capture tab; else what is on the line opened or shut
//   za zo zc zR zM   open or close it, open it, close it, open all, close all
//   ] [           to the next draw or dispatch, the one before
//   Backspace     (State) back to what was shown before a resource
//   p             the line's picture in a tab of its own, with its values
//   m f           a picture's next level; its next layer, face or slice
//   s             the line's shader: its source, or its code disassembled
//   a             the AMD profile kept in the capture, in the Trace tab
//   g             the frame's command buffers as a diagram: what is recorded
//                 in each, and what must come after what
//   yy            copy the line's value
//
// Reading, the state and the pictures are worked out on workers; the pages
// are made from them here.
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_keycode.h>

#include "appgraphics.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "gfxcommands.hpp"
#include "frame.hpp"
#include "gfxpage.hpp"
#include "gfxpicture.hpp"
#include "grid.hpp"
#include "missing.hpp"
#include "picture.h"
#include "pngwrite.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "scripthooks.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr int kSide = 512;        // (a picture's longest, as a page shows it)
constexpr int kSharp = 256;       // (one smaller is drawn with whole pixels, not blurred)
constexpr u32 kRows = 12;         // (lines a picture takes)
constexpr size_t kKept = 64;      // (pictures kept, of draws gone from)
constexpr int kAloneMost = 8192;  // (one's longest side in a tab of its own)

}  // namespace

// A picture as the pages have it.
struct GraphicsFeature::Shown {
    int w = 0, h = 0;  // of rgba
    std::vector<u8> rgba;
    std::string about, why;  // (why: there is none)
    GfxPictureAt at;
    u32 image = 0;   // the renderer's
    u64 device = 0;  // (and which device's)
    u64 used = 0;
};

struct GraphicsFeature::Side {
    u64 doc = 0;
    GfxPage page;
    u64 seen = ~0ull;  // the line its cursor was on
};

struct GraphicsFeature::View {
    std::string path, name;
    std::shared_ptr<const GfxCapture> capture;
    std::shared_ptr<const GfxFrame> frame;
    Side tree, state;
    // What the State tab shows, or is to, and whether a worker is at it.
    struct Of {
        u32 event = ~0u;
        u64 resource = 0;
        bool operator==(const Of&) const = default;
    };
    Of shown, wanted;
    bool asked = false;
    std::vector<Of> back;
    std::map<u64, Shown> pictures;
    std::vector<std::pair<u32, u64>> dropped;  // (images to give back to the renderer, by device)
    std::map<u64, std::pair<int, int>> places;  // (the level and layer chosen of a picture)
    std::stop_source stop;
    u64 clock = 0;
    bool z = false, y = false;
    bool commands = false;  // (its diagram asked for before it was read)
};

namespace {

// The values as a page shows them: its own range for one channel, no alpha.
std::vector<u8> small_picture(const TextureData& t, int* w, int* h) {
    TextureView v;
    v.auto_range = t.channels == 1 || t.lo < 0 || (t.encoded && t.hi > 1);
    v.srgb = !t.encoded && t.channels > 1;
    v.colour_map = false;
    std::vector<u8> px;
    texture_transform(t, v, 0, 0, t.w, t.h, 1, &px);
    const int by = std::max(1, kSharp / std::max({t.w, t.h, 1}));
    *w = t.w * by, *h = t.h * by;
    std::vector<u8> out(static_cast<size_t>(*w) * static_cast<size_t>(*h) * 4);
    for (int y = 0; y < *h; ++y)
        for (int x = 0; x < *w; ++x) {
            const u8* const from = &px[(static_cast<size_t>(y / by) * static_cast<size_t>(t.w) + static_cast<size_t>(x / by)) * 4];
            u8* const to = &out[(static_cast<size_t>(y) * static_cast<size_t>(*w) + static_cast<size_t>(x)) * 4];
            std::copy_n(from, 3, to);
            to[3] = 255;
        }
    return out;
}

std::string number(float v) {
    char s[32];
    std::snprintf(s, sizeof s, "%.4g", static_cast<double>(v));
    return s;
}

// A name as a file can have it.
std::string file_word(std::string s) {
    std::ranges::replace_if(s, [](char c) { return static_cast<unsigned char>(c) < 32 || c == '/' || c == ':' || c == '\\'; }, '-');
    if (s.empty() || s[0] == '.') s = "_" + s;
    return s.substr(0, 120);
}

void pictures_in(const GfxNode& n, std::vector<u64>* out) {
    if (n.picture && n.picture != kGfxThumbnail && std::ranges::find(*out, n.picture) == out->end()) out->push_back(n.picture);
    for (const GfxNode& k : n.kids) pictures_in(k, out);
}

}  // namespace

GraphicsFeature::GraphicsFeature(BufferAccess& docs, PanelHost& panels, LayoutAccess& layout, TaskRunner& tasks, Status& status, Workspace& workspace, ViewAccess& views, FrameAccess& frame, InputAccess& input)
    : docs_(docs), panels_(panels), layout_(layout), tasks_(tasks), status_(status), workspace_(workspace), views_(views), frame_(frame), input_(input) {}

GraphicsFeature::~GraphicsFeature() {
    for (const Shared& v : open_) v->stop.request_stop();
}

GraphicsFeature::Shared GraphicsFeature::of_tab(u64 doc) const {
    for (const Shared& v : open_)
        if (doc && (v->tree.doc == doc || v->state.doc == doc)) return v;
    return nullptr;
}

void GraphicsFeature::job(const Shared& v, std::function<std::function<void()>(std::stop_token)> work) {
    ++busy_;
    tasks_.job([this, mine = v->stop, work = std::move(work)](std::stop_token closing) mutable -> std::function<void()> {
        const std::stop_callback both(closing, [&] { mine.request_stop(); });
        std::function<void()> back = work(mine.get_token());
        return [this, mine, back = std::move(back)] {
            --busy_;
            if (mine.stop_requested() || !back) return;
            back();
            status_.redraw();
        };
    });
}

// ---------------------------------------------------------------- opening

bool GraphicsFeature::opens(const std::string& path) { return gfx_opens(path); }

void GraphicsFeature::choose() {
    const std::string here = docs_.front_path(), root = workspace_.build_root();
    status_.ask_file("Open a graphics capture (.rdc, or RenderDoc's .zip.xml)", here.empty() ? root + "/" : here, [this, root](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        const std::string path = typed[0] == '/' || is_remote(typed) ? typed : root + "/" + typed;
        if (!is_remote(path) && fs_kind(path) != 1) return "No file " + path;
        open(path);
        return {};
    });
}

bool GraphicsFeature::open(const std::string& path) {
    for (const Shared& v : open_)
        if (v->path == path && v->tree.doc && panels_.tab_open(v->tree.doc)) return layout_.tab_focus(v->tree.doc), true;
    if (std::ranges::any_of(open_, [&](const Shared& v) { return v->path == path && !v->tree.doc; })) return true;  // (being read)
    const Shared v = open_.emplace_back(std::make_shared<View>());
    v->path = path;
    v->name = base_name(path);
    const std::string note = "Reading " + v->name + "\xE2\x80\xA6";
    status_.notify(note);
    job(v, [this, v, note, path](std::stop_token stop) -> std::function<void()> {
        const auto c = std::make_shared<GfxCapture>();
        const auto f = std::make_shared<GfxFrame>();
        std::string why;
        const bool good = gfx_read_file(path, c.get(), &why, stop) && gfx_frame(c, f.get(), &why, stop);
        const auto root = std::make_shared<GfxNode>(good ? gfx_tree(*f, base_name(path)) : GfxNode{});
        const auto thumb = std::make_shared<Shown>();
        if (good && !c->thumbnail.empty()) {
            BlitPicture p{};
            char err[256] = "";
            if (blit_picture_read(c->thumbnail.data(), c->thumbnail.size(), kSide, &p, err, sizeof err)) {
                thumb->w = p.w, thumb->h = p.h;
                thumb->rgba.assign(p.rgba, p.rgba + static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4);
                thumb->about = "as RenderDoc kept it, made smaller";
                blit_picture_free(&p);
            } else {
                thumb->why = err;
            }
        }
        return [this, v, note, good, why, c, f, root, thumb] {
            status_.unnotify(note);
            if (!good) {
                std::erase(open_, v);
                return status_.notify("Cannot read " + v->name + ": " + why, 1);
            }
            v->capture = c;
            v->frame = f;
            v->pictures[kGfxThumbnail] = std::move(*thumb);
            v->tree.page.set(std::move(*root));
            opened(v);
        };
    });
    return true;
}

// The two tabs made, the cursor on the first draw.
void GraphicsFeature::opened(const Shared& v) {
    Doc* const d = layout_.view_tab_add([&](Doc& t) {
        t.title = "Capture: " + v->name;
        t.read_only = true;
        t.no_numbers = true;
        t.lang = "-";
        t.page_of = v->path;
    });
    if (!d) return std::erase(open_, v), void();
    v->tree.doc = d->id;
    d->style_bits[GfxPage::kBad] = kInkDiagnostic << kCellInkShift;
    u32 first = 0;
    const std::vector<GfxEvent>& events = v->frame->events;
    while (first < events.size() && events[first].what != GfxWhat::kDraw && events[first].what != GfxWhat::kDispatch) ++first;
    if (first < events.size()) v->tree.page.reveal(first);
    fill(*v, v->tree, 0);
    if (const i64 line = first < events.size() ? v->tree.page.line_of_event(first) : -1; line >= 0) fill(*v, v->tree, line);
    layout_.tab_focus(v->tree.doc);
    if (std::exchange(v->commands, false)) commands(v);
}

// ---------------------------------------------------------------- its commands as a diagram

void GraphicsFeature::commands(const Shared& v) {
    job(v, [this, frame = v->frame, tab = v->tree.doc, name = v->name](std::stop_token) -> std::function<void()> {
        GpuGraph g;
        std::string why;
        if (!gfx_command_graph(*frame, &g, &why)) return [this, name, why] { status_.notify("No diagram of " + name + ": " + why, 1); };
        return [this, page = gpu_graph_page(g, "", tab, name)]() mutable { panels_.open_diagram(std::move(page)); };
    });
}

void GraphicsFeature::graph() {
    const Doc* const front = docs_.front_doc();
    if (const Shared v = front ? of_tab(front->id) : nullptr) return commands(v);
    auto dot = [](const std::string& path) { return path.ends_with(".dot") || path.ends_with(".gv"); };
    const std::string here = docs_.front_path(), root = workspace_.build_root();
    if (front && dot(front->ed.path)) return panels_.diagram_beside();
    status_.ask_file("A graph CUDA, HIP or SYCL printed (.dot), or a graphics capture (.rdc, .zip.xml)", here.empty() ? root + "/" : here, [this, root, dot](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        const std::string path = typed[0] == '/' || is_remote(typed) ? typed : root + "/" + typed;
        if (!is_remote(path) && fs_kind(path) != 1) return "No file " + path;
        if (dot(path)) {
            if (docs_.open_file(path, true) && docs_.front_path() == path) panels_.diagram_beside();
            return {};
        }
        if (!opens(path)) return base_name(path) + " is not a graph (.dot) or a graphics capture (.rdc, .zip.xml)";
        open(path);
        for (const Shared& v : open_)
            if (v->path == path) return v->frame ? commands(v) : void(v->commands = true), std::string();
        return {};
    });
}

bool GraphicsFeature::event_go(u64 tab, u32 event) {
    const Shared v = of_tab(tab);
    if (!v || v->tree.doc != tab || !panels_.tab_open(tab)) return false;
    layout_.tab_focus(tab);
    go(v, event);
    status_.redraw();
    return true;
}

void GraphicsFeature::fill(View& v, Side& s, i64 line) {
    Doc* const d = docs_.find_doc(s.doc);
    if (!d) return;
    GfxPage::Text t = s.page.fill([&](u64 of, std::string* about) -> u32 {
        const auto it = v.pictures.find(of);
        if (it == v.pictures.end()) return *about = "Reading its picture\xE2\x80\xA6", 0;
        Shown& p = it->second;
        p.used = ++v.clock;
        const std::string name = of == kGfxThumbnail ? "" : v.frame->name_of(of) + ", ";
        *about = p.why.empty() ? name + p.about : name + "no picture: " + p.why;
        return p.w ? kRows : 0;
    });
    panels_.view_fill(d->id, std::move(t.text), std::move(t.off), std::move(t.style), line, 0);
}

void GraphicsFeature::forget(View& v) {
    v.stop.request_stop();
    Renderer& gpu = frame_.renderer();
    for (auto& [_, p] : v.pictures)
        if (p.image && p.device == gpu.device_generation()) gpu.image_drop(p.image);
    std::erase_if(open_, [&](const Shared& o) { return o.get() == &v; });
}

// ---------------------------------------------------------------- the state at the cursor

void GraphicsFeature::tick() {
    for (const Shared& v : std::vector(open_)) {
        if (!v->tree.doc) continue;  // (being read)
        if (!panels_.tab_open(v->tree.doc)) {
            // (The State tab is nothing without it.)
            if (v->state.doc && panels_.tab_open(v->state.doc)) layout_.tab_close_here(v->state.doc);
            forget(*v);
            continue;
        }
        const Doc* front = docs_.front_doc();
        if (!front || front->id != v->tree.doc) continue;
        const u64 line = front->ed.buf.line_of(front->ed.cursor());
        if (line == v->tree.seen) continue;
        v->tree.seen = line;
        const GfxNode* n = v->tree.page.at(line);
        if (n && (n->event != ~0u || n->resource)) v->back.clear(), ask(v, n->event, n->event != ~0u ? 0 : n->resource);
    }
}

void GraphicsFeature::ask(const Shared& v, u32 event, u64 resource) {
    v->wanted = {event, resource};
    if (!v->asked && (v->wanted != v->shown || !panels_.tab_open(v->state.doc))) ask_next(v);
}

void GraphicsFeature::ask_next(const Shared& v) {
    v->asked = true;
    const View::Of of = v->wanted;
    std::vector<u64> have;
    for (const auto& [id, _] : v->pictures) have.push_back(id);
    job(v, [this, v, of, have, frame = v->frame, places = v->places](std::stop_token stop) -> std::function<void()> {
        const auto root = std::make_shared<GfxNode>(of.event != ~0u ? gfx_state(*frame, of.event) : gfx_resource(*frame, of.resource));
        std::vector<u64> ids;
        pictures_in(*root, &ids);
        const auto made = std::make_shared<std::map<u64, Shown>>();
        for (const u64 id : ids) {
            if (stop.stop_requested()) break;
            if (std::ranges::find(have, id) != have.end()) continue;
            Shown& p = (*made)[id];
            if (const auto at = places.find(id); at != places.end()) p.at.level = at->second.first, p.at.layer = at->second.second;
            TextureData t;
            if (!gfx_picture(*frame, id, &p.at, &t, &p.why, kSide)) continue;
            p.rgba = small_picture(t, &p.w, &p.h);
            p.about = p.at.from;
            if (p.at.levels > 1) p.about += ", level " + std::to_string(p.at.level) + " of 0 to " + std::to_string(p.at.levels - 1);
            if (p.at.layers > 1) p.about += ", layer " + std::to_string(p.at.layer) + " of 0 to " + std::to_string(p.at.layers - 1);
            if (t.channels == 1) p.about += ", black is " + number(t.lo) + " and white " + number(t.hi);
        }
        return [this, v, of, root, made] {
            v->asked = false;
            for (auto& [id, p] : *made) v->pictures[id] = std::move(p);
            if (v->wanted != of) return ask_next(v);  // (the cursor went on meanwhile)
            const bool same = v->state.doc && panels_.tab_open(v->state.doc);
            if (!same) {
                Doc* const front = docs_.front_doc();
                const u64 keyboard = front ? front->id : 0;
                Doc* const d = layout_.new_doc_beside();
                d->title = "State: " + v->name;
                d->read_only = true;
                d->no_numbers = true;
                d->lang = "-";
                d->page_of = v->path;
                d->style_bits[GfxPage::kBad] = kInkDiagnostic << kCellInkShift;
                v->state.doc = d->id;
                if (keyboard) layout_.tab_focus(keyboard);
            }
            // (One draw's after another's: the cursor on the line of the same name.)
            const std::string at = same ? v->state.page.path_at(static_cast<u64>(std::max<i64>(0, panels_.tab_cursor_line(v->state.doc)))) : "";
            const bool alike = (v->shown.event != ~0u) == (of.event != ~0u);
            v->shown = of;
            v->state.page.set(std::move(*root));
            fill(*v, v->state, -1);
            const i64 line = alike ? v->state.page.line_of_path(at) : 0;
            fill(*v, v->state, std::max<i64>(0, line));
            // Pictures of draws long gone from, let go.
            while (v->pictures.size() > kKept) {
                const auto oldest = std::ranges::min_element(v->pictures, {}, [](const auto& p) { return p.first == kGfxThumbnail ? ~0ull : p.second.used; });
                if (oldest->second.image) v->dropped.emplace_back(oldest->second.image, oldest->second.device);
                v->pictures.erase(oldest);
            }
        };
    });
}

// To an event, in the Capture tab.
void GraphicsFeature::go(const Shared& v, u32 event, bool on_the_way) {
    if (!v->tree.page.reveal(event)) return;
    fill(*v, v->tree, -1);
    const i64 line = v->tree.page.line_of_event(event);
    if (line >= 0) fill(*v, v->tree, line);
    v->tree.seen = static_cast<u64>(std::max<i64>(0, line));
    if (!on_the_way) v->back.clear();
    ask(v, event, 0);
}

// To the next draw or dispatch, or the one before.
void GraphicsFeature::step(const Shared& v, int by) {
    const std::vector<GfxEvent>& events = v->frame->events;
    const GfxNode* const on = v->tree.page.at(static_cast<u64>(std::max<i64>(0, panels_.tab_cursor_line(v->tree.doc))));
    i64 at = v->shown.event != ~0u ? static_cast<i64>(v->shown.event) : on && on->event != ~0u ? static_cast<i64>(on->event) : -1;
    if (v->wanted.event != ~0u && v->asked) at = static_cast<i64>(v->wanted.event);
    for (at += by; at >= 0 && at < static_cast<i64>(events.size()); at += by) {
        const GfxWhat w = events[static_cast<size_t>(at)].what;
        if (w == GfxWhat::kDraw || w == GfxWhat::kDispatch) return go(v, static_cast<u32>(at));
    }
    status_.notify(by > 0 ? "No draw after it" : "No draw before it");
}

// ---------------------------------------------------------------- pictures and shaders

// A picture's next level, or its next layer.
void GraphicsFeature::picture_other(const Shared& v, u64 of, bool level) {
    const auto it = v->pictures.find(of);
    if (it == v->pictures.end() || of == kGfxThumbnail) return;
    GfxPictureAt at = it->second.at;
    const int all = level ? at.levels : at.layers;
    if (all < 2) return status_.notify(level ? "It has one level" : "It has one layer");
    (level ? at.level : at.layer) = ((level ? at.level : at.layer) + 1) % all;
    if (level) at.layer = 0;  // (a smaller level of a volume has fewer)
    v->places[of] = {at.level, at.layer};
    if (it->second.image) v->dropped.emplace_back(it->second.image, it->second.device);
    v->pictures.erase(it);
    v->wanted = v->shown;
    if (!v->asked) ask_next(v);
}

// A picture as a file of blit's own, 8 bits of colour a PNG and all else its
// values (NumPy), opened as any such file is.
void GraphicsFeature::picture_open(const Shared& v, u64 of) {
    if (of == kGfxThumbnail) {
        const std::string dir = cache_dir() + "/graphics", path = dir + "/" + file_word(v->name) + (v->capture->thumbnail.starts_with("\x89PNG") ? ".png" : ".jpg");
        std::string why;
        if (!fs_mkdirs(dir, &why) || !fs_write(path, v->capture->thumbnail, &why)) return status_.notify("Cannot keep the picture: " + why, 1);
        return views_.open_data_picture(path);
    }
    const auto place = v->places.find(of);
    const std::pair<int, int> at = place == v->places.end() ? std::pair(0, 0) : place->second;
    job(v, [this, frame = v->frame, name = v->name, of, at](std::stop_token) -> std::function<void()> {
        GfxPictureAt where;
        where.level = at.first, where.layer = at.second;
        TextureData t;
        std::string why, path;
        if (gfx_picture(*frame, of, &where, &t, &why, kAloneMost)) {
            std::string file = file_word(name) + " " + file_word(frame->name_of(of));
            if (at.first) file += " level " + std::to_string(at.first);
            if (at.second) file += " layer " + std::to_string(at.second);
            const std::string dir = cache_dir() + "/graphics";
            const bool plain = t.encoded && t.channels >= 3 && t.lo >= 0 && t.hi <= 1 && !t.nans;
            path = dir + "/" + file + (plain ? ".png" : ".npy");
            std::string bytes;
            if (plain) {
                std::vector<u8> px(static_cast<size_t>(t.w) * static_cast<size_t>(t.h) * 4, 255);
                for (size_t i = 0; i < px.size() / 4; ++i)
                    for (size_t c = 0; c < static_cast<size_t>(t.channels); ++c) px[i * 4 + c] = static_cast<u8>(std::lround(t.px[i * static_cast<size_t>(t.channels) + c] * 255));
                bytes = png_write_plain(px.data(), t.w, t.h, 4);
            } else {
                bytes = texture_write_npy(t);
            }
            if (!fs_mkdirs(dir, &why) || !fs_write(path, bytes, &why)) path.clear();
        }
        return [this, path, why] {
            if (path.empty()) return status_.notify("No picture: " + why, 1);
            views_.open_data_picture(path);
        };
    });
}

// A shader's source, where the capture has it; else its code, as SPIR-V
// Tools write it out, or its bytes.
void GraphicsFeature::shader_open(const Shared& v, u64 of) {
    job(v, [this, frame = v->frame, name = v->name, of](std::stop_token stop) -> std::function<void()> {
        std::string text, bytes, lang = "glsl", said;
        const std::string title = frame->name_of(of);
        if (!gfx_shader(*frame, of, &text, &bytes)) return [this, title] { status_.notify(title + ": the capture has no code of it", 1); };
        if (text.empty()) {
            const bool spirv = bytes.starts_with("\x03\x02\x23\x07");
            if (spirv) {
                ProcessSpec spec;
                spec.argv = {"spirv-dis", "--no-color", "-"};
                spec.in = Stdio::kPipe;
                const int got = process_run(spec, &text, 30'000, stop, bytes);
                if (got == 0 && !text.empty()) lang = "spirv";
                else text.clear(), said = got == kProcessFailed || got == 127 ? not_installed("spirv-dis", "") + " (SPIR-V Tools): these are " + title + "'s bytes" : "spirv-dis could not read " + title + ": these are its bytes";
            }
            if (text.empty()) {
                const std::string dir = cache_dir() + "/graphics", path = dir + "/" + file_word(name) + " " + file_word(title) + (spirv ? ".spv" : ".dxbc");
                std::string why;
                if (!fs_mkdirs(dir, &why) || !fs_write(path, bytes, &why)) return [this, why] { status_.notify("Cannot keep the shader: " + why, 1); };
                return [this, path, said] {
                    views_.hex_edit(path, 0);
                    if (!said.empty()) status_.notify(said, 1);
                };
            }
        }
        return [this, title, text, lang] { layout_.doc_open_where(title, text, true, "tab", lang, true); };
    });
}

// ---------------------------------------------------------------- keys

bool GraphicsFeature::key(const SDL_KeyboardEvent& k) {
    Doc* const d = docs_.front_doc();
    const Shared v = d ? of_tab(d->id) : nullptr;
    if (!v || !panels_.view_keys() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    const bool in_state = d->id == v->state.doc;
    Side& s = in_state ? v->state : v->tree;
    auto took = [&] {
        panels_.key_taken();
        status_.redraw();
        return true;
    };
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const GfxNode* const n = s.page.at(line);
    // (`how`: 1 open, 0 shut, -1 the other way)
    auto fold = [&](int how) {
        const bool on = how < 0 ? !s.page.open(line) : how != 0;
        const GfxNode* const moved = s.page.set_open(line, on);
        if (!moved) return;
        fill(*v, s, -1);
        const i64 to = s.page.line_of(moved);
        fill(*v, s, std::max<i64>(0, to));
        if (!in_state) v->tree.seen = static_cast<u64>(std::max<i64>(0, to));
    };
    const bool z = std::exchange(v->z, false), y = std::exchange(v->y, false);
    if (z) {
        if (shift && (k.key == SDLK_R || k.key == SDLK_M)) {
            const std::string at = s.page.path_at(line);
            s.page.all(k.key == SDLK_R);
            fill(*v, s, -1);
            // (Shut: on the nearest of what the line was in.)
            std::string up = at;
            i64 to = s.page.line_of_path(up);
            while (to < 0 && !up.empty()) up.resize(up.rfind('\x1f') == std::string::npos ? 0 : up.rfind('\x1f')), to = s.page.line_of_path(up);
            fill(*v, s, std::max<i64>(0, to));
        } else if (!shift && (k.key == SDLK_A || k.key == SDLK_O || k.key == SDLK_C)) {
            fold(k.key == SDLK_A ? -1 : k.key == SDLK_O);
        }
        return took();
    }
    if (y) {
        if (!shift && k.key == SDLK_Y && n) {
            clip_ = n->value.empty() ? n->name : n->value;
            input_.clip_set(clip_);
            status_.notify("Copied " + clip_);
        }
        return took();
    }
    if (shift) return false;
    const u64 picture = s.page.picture_at(line);
    switch (k.key) {
        case SDLK_Z: return v->z = true, took();
        case SDLK_Y: return v->y = true, took();
        case SDLK_RIGHTBRACKET: return step(v, 1), took();
        case SDLK_LEFTBRACKET: return step(v, -1), took();
        case SDLK_BACKSPACE:
            if (!in_state) return false;
            if (v->back.empty()) return status_.notify("Nothing was shown before it"), took();
            {
                const View::Of of = v->back.back();
                v->back.pop_back();
                ask(v, of.event, of.resource);
            }
            return took();
        case SDLK_A:
            if (v->capture->profile.empty()) return status_.notify("The capture has no AMD profile"), took();
            return panels_.open_trace(v->path), took();
        case SDLK_G: return commands(v), took();
        case SDLK_M: case SDLK_F:
            if (!picture) return status_.notify("No picture is on the line"), took();
            return picture_other(v, picture, k.key == SDLK_M), took();
        case SDLK_P: {
            const u64 of = picture ? picture : n ? n->resource : 0;
            if (!of) return status_.notify("No picture is on the line"), took();
            return picture_open(v, of), took();
        }
        case SDLK_S:
            if (!n || !n->resource) return status_.notify("No shader is on the line"), took();
            return shader_open(v, n->resource), took();
        default: break;
    }
    if (!enter) return false;
    if (picture) return picture_open(v, picture), took();
    if (!n) return took();
    if (in_state && n->event != ~0u) return v->back.push_back(v->shown), go(v, n->event, true), took();
    if (in_state && n->resource) {
        if (v->shown.resource == n->resource) return took();
        v->back.push_back(v->shown);
        return ask(v, ~0u, n->resource), took();
    }
    if (!in_state && n->kids.empty()) {
        // (The State tab, made again if it was closed.)
        if (v->state.doc && panels_.tab_open(v->state.doc)) layout_.tab_focus(v->state.doc);
        else if (n->event != ~0u || n->resource) ask(v, n->event, n->event != ~0u ? 0 : n->resource);
        return took();
    }
    return fold(-1), took();
}

// ---------------------------------------------------------------- painting

void GraphicsFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font) {
    if (open_.empty()) return;
    Renderer& gpu = frame_.renderer();
    for (const Shared& v : open_) {
        for (const auto& [image, device] : v->dropped)
            if (device == gpu.device_generation()) gpu.image_drop(image);
        v->dropped.clear();
    }
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& t = fd.views[vi];
        const Shared v = of_tab(t.grid.doc);
        if (!v) continue;
        const Side& s = v->tree.doc == t.grid.doc ? v->tree : v->state;
        const Font& f = t.font ? *t.font : font;
        const int cw = f.cell_w(), ch = f.cell_h();
        const int left = t.x - static_cast<int>(t.origin[0]) + static_cast<int>(t.grid.lead) * cw;
        for (const GfxPage::Picture& at : s.page.pictures()) {
            const auto it = v->pictures.find(at.of);
            if (it == v->pictures.end() || !it->second.w) continue;
            // (Any of its lines on show says where it is.)
            i64 row = 0;
            bool on = false;
            for (u32 i = 0; i < at.rows && !on; ++i)
                if (const i64 r = t.grid.row_of(at.line + i); r >= 0) row = r - static_cast<i64>(i), on = true;
            if (!on) continue;
            Shown& p = it->second;
            const int x = left + static_cast<int>(at.indent) * cw, y = t.y - static_cast<int>(t.origin[1]) + static_cast<int>(row) * ch;
            const int room_w = std::max(ch, t.x + t.w - 2 * cw - (t.x + static_cast<int>(t.grid.lead + at.indent) * cw)), room_h = static_cast<int>(at.rows) * ch - ch / 3;
            const double by = std::min(static_cast<double>(room_w) / p.w, static_cast<double>(room_h) / p.h);
            const int w = std::max(1, static_cast<int>(p.w * by)), h = std::max(1, static_cast<int>(p.h * by));
            if (!p.image || p.device != gpu.device_generation()) {
                p.image = gpu.image_add(p.rgba.data(), p.w, p.h);
                p.device = gpu.device_generation();
            }
            if (!p.image || fd.picture_count >= std::size(fd.pictures)) continue;
            ui.after(fd.popup_count);
            ui.clip(t.x, t.y, t.x + t.w, t.y + t.h);
            const float* const edge = theme.palette[kInkMuted];
            ui.rect(x - 1, y - 1, w + 2, 1, edge);
            ui.rect(x - 1, y + h, w + 2, 1, edge);
            ui.rect(x - 1, y, 1, h, edge);
            ui.rect(x + w, y, 1, h, edge);
            PictureDraw& d = fd.pictures[fd.picture_count++];
            d = PictureDraw{};
            d.image = p.image;
            d.rect[0] = static_cast<float>(x), d.rect[1] = static_cast<float>(y), d.rect[2] = static_cast<float>(x + w), d.rect[3] = static_cast<float>(y + h);
            d.clip[0] = t.x, d.clip[1] = t.y, d.clip[2] = t.x + t.w, d.clip[3] = t.y + t.h;
            d.after = fd.popup_count;
        }
    }
}

void GraphicsFeature::to(const std::string& text) {
    const Doc* const d = docs_.front_doc();
    const Shared v = d ? of_tab(d->id) : nullptr;
    if (!v) return;
    Side& s = v->tree.doc == d->id ? v->tree : v->state;
    for (u64 i = 0; i < s.page.lines(); ++i)
        if (const GfxNode* const n = s.page.at(i); n && (n->name + "  " + n->value).contains(text)) return fill(*v, s, static_cast<i64>(i));
}

std::string GraphicsFeature::dump() const {
    const Doc* d = docs_.front_doc();
    Shared v = d ? of_tab(d->id) : nullptr;
    if (!v && !open_.empty()) v = open_.back();
    if (!v) return "no capture";
    if (!v->tree.doc) return "reading";
    const Side& s = d && d->id == v->state.doc ? v->state : v->tree;
    std::string all = panels_.tab_text(s.doc);
    std::string out = std::to_string(panels_.tab_cursor_line(s.doc) + 1) + "|";
    // (The lines that are a picture's: as one.)
    bool blank = false;
    for (size_t from = 0; from < all.size();) {
        const size_t end = std::min(all.find('\n', from), all.size());
        const bool none = end == from;
        if (!none) out += all.substr(from, end - from) + "|";
        else if (!blank) out += "[picture]|";
        blank = none;
        from = end + 1;
    }
    return out + " copied: " + clip_;
}

}  // namespace blit

#include "render.hpp"
#include "compat.hpp"  // (BLIT_HAS_EMBED)

#include <SDL3/SDL.h>
#if defined(__APPLE__)
#include <SDL3/SDL_metal.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

#include "fsio.hpp"
#include "paintindex.hpp"

namespace blit {

// Inserts (inlay hints) take room in their line, left of the view as well:
// scrolled sideways, the view's left edge is a column of the line as drawn
// with them. So a line with any left of first_col starts its row further
// left, at its first character at or past that edge (each row's start, as
// GridSpec::row_cols: the rest start at first_col). False if none does.
static bool insert_starts(const GridSpec& g, std::vector<u32>& starts) {
    const u64 first = g.first_col;
    const std::span<const GridNote> in = g.inserts;
    bool any = false;
    for (size_t i = 0; i < in.size();) {
        const u64 line = in[i].line;
        size_t j = i;
        while (j < in.size() && in[j].line == line) ++j;  // [i, j): this line's, left to right
        const i64 r = in[i].col < first ? g.row_of(line) : -1;
        if (r >= 0) {
            // The first column c where c, and the inserts up to it, reach
            // the edge: between two inserts' columns those before count.
            u64 from = 0, before = 0, start = ~0ull;
            for (size_t k = i; k < j && start == ~0ull; ++k) {
                const u64 c = std::max(from, first > before ? first - before : 0);
                if (in[k].col > from && c < in[k].col) start = c;
                from = in[k].col;
                before += in[k].count;
            }
            if (start == ~0ull) start = std::max(from, first > before ? first - before : 0);
            if (!any) starts.assign(g.rows, g.first_col);
            any = true;
            starts[static_cast<size_t>(r)] = static_cast<u32>(start);
        }
        i = j;
    }
    return any;
}

// A wrapped line's inserts, each on the row its column is in, after the
// text before it there. The wrap made room for them (wrap.hpp); one too
// wide for any row is cut short, never the text.
static void insert_wrapped(const GridSpec& g, u32* cells, std::span<const GridNote> in, u32 r) {
    const u32 lead = std::min(g.lead, g.cols);
    const u64 cols = std::min<u64>(g.cols - lead, g.wrap_cols ? g.wrap_cols : g.cols - lead);
    size_t k = 0;
    for (const u64 line = in[0].line; r < g.rows && g.line_at(r) == line && k < in.size(); ++r) {
        u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
        const u64 start = g.col_at(r), end = g.end_at(r);  // (where its part of the line starts, and where the next row's does)
        while (k < in.size() && in[k].col < start) ++k;    // (on rows above the view)
        if (k == in.size() || in[k].col >= end) continue;
        u64 used = end != ~0ull ? std::min(end - start, cols) : cols;  // (its text: on the line's last row, up to its last cell)
        if (end == ~0ull) {
            while (used >= 4 && (row[used - 1] | row[used - 2] | row[used - 3] | row[used - 4]) == 0) used -= 4;  // (four blank cells at a time)
            while (used > 0 && row[used - 1] == 0) --used;
        }
        while (used > 0 && (row[used - 1] & 0xFFFFu) == ' ') --used;  // (spaces at its end may go: one hangs past the edge)
        for (u64 shift = 0; k < in.size() && in[k].col < end; ++k) {
            const GridNote& n = in[k];
            const u64 at = n.col - start + shift;
            used = std::max(used, at);  // (past the text's last cell: what is between stays blank)
            const u64 w = std::min<u64>(n.count, cols > used ? cols - used : 0);
            if (w == 0) continue;
            std::memmove(row + at + w, row + at, static_cast<size_t>(used - at) * sizeof(u32));
            std::memcpy(row + at, n.cells, static_cast<size_t>(w) * sizeof(u32));
            shift += w, used += w;
        }
    }
}

// Puts a spec's inserts in at their columns, moving the rest of each row
// right (what is pushed past the edge goes). A row that starts left of
// first_col (insert_starts()) first moves right by what of the inserts
// before its first character is still in view, and shows that much of
// them. Called after decorate_grid(), so that underlines and notes move
// with their text, and before round_selection(). Done after the fill, not
// in it, and not in grid.cpp, whose fill loop is sensitive to how the code
// around it lies: the fill costs the same with inlay hints on as off.
static void insert_notes(const GridSpec& g, u32* cells) {
    const u32 lead = std::min(g.lead, g.cols);
    const u64 cols = g.cols - lead, first = g.first_col;
    const std::span<const GridNote> in = g.inserts;
    for (size_t i = 0; i < in.size();) {
        const u64 line = in[i].line;
        size_t j = i;
        while (j < in.size() && in[j].line == line) ++j;  // [i, j): this line's, left to right
        if (const i64 r = g.row_of(line); r >= 0 && g.row_ends) {
            insert_wrapped(g, cells, in.subspan(i, j - i), static_cast<u32>(r));
        } else if (r >= 0) {
            u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
            const u64 start = g.col_at(static_cast<u32>(r));  // (where the row starts in its line)
            size_t k = i;
            u64 before = 0;  // (the inserts before its first character: out of view)
            for (; k < j && in[k].col < start; ++k) before += in[k].count;
            u64 at_start = 0;
            for (size_t m = k; m < j && in[m].col == start; ++m) at_start += in[m].count;
            // Those just before its first character: as much of them as is
            // right of the edge, the row's text moved right to make room.
            const u64 left = start + before + at_start > first ? start + before + at_start - first : 0;
            if (left > 0 && left < cols) std::memmove(row + left, row, static_cast<size_t>(cols - left) * sizeof(u32));
            for (i64 x = static_cast<i64>(start + before) - static_cast<i64>(first); k < j && in[k].col == start; x += in[k].count, ++k)
                for (u32 c = 0; c < in[k].count; ++c)
                    if (x + c >= 0 && static_cast<u64>(x + c) < std::min(left, cols)) row[x + c] = in[k].cells[c];
            u64 shift = left;  // (columns the notes already put in on this row have taken)
            for (; k < j; ++k) {
                const GridNote& n = in[k];
                const u64 at = n.col - start + shift;
                if (at >= cols) break;
                const u64 w = std::min<u64>(n.count, cols - at);
                if (at + w < cols) std::memmove(row + at + w, row + at, static_cast<size_t>(cols - at - w) * sizeof(u32));
                std::memcpy(row + at, n.cells, static_cast<size_t>(w) * sizeof(u32));
                shift += w;
            }
        }
        i = j;
    }
}

namespace {

// Compiled shaders, baked in with C++26 #embed. See shaders/build.sh. Metal
// takes compiled libraries when there are any (they need Xcode's compiler
// to make) and the source otherwise; Vulkan takes SPIR-V.
#if defined(__APPLE__)
#if __has_embed("../shaders/gen/grid.vert.metallib") && __has_embed("../shaders/gen/grid.frag.metallib") && \
    __has_embed("../shaders/gen/grid_fx.frag.metallib") && __has_embed("../shaders/gen/grid_dim.frag.metallib") && \
    __has_embed("../shaders/gen/popup.frag.metallib") && __has_embed("../shaders/gen/popup_fx.frag.metallib") && \
    __has_embed("../shaders/gen/image.frag.metallib")
#define BLIT_SHADERS_COMPILED 1
const u8 kVert[] = {
#embed "../../shaders/gen/grid.vert.metallib"
};
const u8 kText[] = {
#embed "../../shaders/gen/grid.frag.metallib"
};
const u8 kTextFx[] = {
#embed "../../shaders/gen/grid_fx.frag.metallib"
};
const u8 kTextDim[] = {
#embed "../../shaders/gen/grid_dim.frag.metallib"
};
const u8 kPopup[] = {
#embed "../../shaders/gen/popup.frag.metallib"
};
const u8 kPopupFx[] = {
#embed "../../shaders/gen/popup_fx.frag.metallib"
};
const u8 kImage[] = {
#embed "../../shaders/gen/image.frag.metallib"
};
#else
#define BLIT_SHADERS_COMPILED 0
const u8 kVert[] = {
#embed "../../shaders/gen/grid.vert.msl"
};
const u8 kText[] = {
#embed "../../shaders/gen/grid.frag.msl"
};
const u8 kTextFx[] = {
#embed "../../shaders/gen/grid_fx.frag.msl"
};
const u8 kTextDim[] = {
#embed "../../shaders/gen/grid_dim.frag.msl"
};
const u8 kPopup[] = {
#embed "../../shaders/gen/popup.frag.msl"
};
const u8 kPopupFx[] = {
#embed "../../shaders/gen/popup_fx.frag.msl"
};
const u8 kImage[] = {
#embed "../../shaders/gen/image.frag.msl"
};
#endif
#else
#define BLIT_SHADERS_COMPILED 1
const u8 kVert[] = {
#if BLIT_HAS_EMBED
#embed "../../shaders/gen/grid.vert.spv"
#else
#include "embed/grid.vert.spv.inc"
#endif
};
const u8 kText[] = {
#if BLIT_HAS_EMBED
#embed "../../shaders/gen/grid.frag.spv"
#else
#include "embed/grid.frag.spv.inc"
#endif
};
const u8 kTextFx[] = {
#if BLIT_HAS_EMBED
#embed "../../shaders/gen/grid_fx.frag.spv"
#else
#include "embed/grid_fx.frag.spv.inc"
#endif
};
const u8 kTextDim[] = {
#if BLIT_HAS_EMBED
#embed "../../shaders/gen/grid_dim.frag.spv"
#else
#include "embed/grid_dim.frag.spv.inc"
#endif
};
const u8 kPopup[] = {
#if BLIT_HAS_EMBED
#embed "../../shaders/gen/popup.frag.spv"
#else
#include "embed/popup.frag.spv.inc"
#endif
};
const u8 kPopupFx[] = {
#if BLIT_HAS_EMBED
#embed "../../shaders/gen/popup_fx.frag.spv"
#else
#include "embed/popup_fx.frag.spv.inc"
#endif
};
const u8 kImage[] = {
#if BLIT_HAS_EMBED
#embed "../../shaders/gen/image.frag.spv"
#else
#include "embed/image.frag.spv.inc"
#endif
};
#endif

// Mirrors the std140 block in shaders/grid.frag.
struct Uniforms {
    float bg[4], fg[4], sel[4], cur_color[4], thumb_color[4];
    float cur_rect[4], thumb_rect[4];
    float cell[2], inv_cell[2], origin[2], inv_atlas[2];
    u32 cols, rows, atlas_shift, cell_base;
    float frame_rect[4], border[4], squiggle[4], guide[4];
    float tint_rect[4], tint_color[4];
    float radii[4], shadow[4], inset[4], fx[4];
    float palette[32][4];
    float tones[8][4];  // a popup's: the backgrounds of lit cells that name one of them (bits 21-23; 0 names none)
    float colour_inv[4];  // 1 / the colour atlas's size
    u32 colour_at[4];     // the first colour glyph's slot, and its row in the atlas
};
static_assert(sizeof(Uniforms) == 992);

// Mirrors the block in shaders/image.frag (at the start of a Uniforms' room).
struct PictureUniforms {
    float rect[4], fx[4], check_a[4], check_b[4];
};
static_assert(sizeof(PictureUniforms) <= sizeof(Uniforms));

}  // namespace

Renderer::~Renderer() {
    release();
    while (!extra_.empty()) drop_window(extra_.back().id);
    if (gpu_) blit_gpu_destroy(gpu_);
#if defined(__APPLE__)
    if (view_) SDL_Metal_DestroyView(static_cast<SDL_MetalView>(view_));
#endif
}

int Renderer::add_window(SDL_Window* win, std::string* err) {
    if (!gpu_ || !first_ || !win) {
        if (err) *err = "no window to draw beside";
        return 0;
    }
    void* surface = win;
    Extra x;
    x.win = win;
#if defined(__APPLE__)
    x.view = SDL_Metal_CreateView(win);
    if (!x.view) {
        if (err) *err = std::string("cannot make a Metal view: ") + SDL_GetError();
        return 0;
    }
    surface = SDL_Metal_GetLayer(static_cast<SDL_MetalView>(x.view));
#endif
    x.surface = surface;
    x.gpu = blit_gpu_window_add(gpu_, surface);
    if (!x.gpu) {
#if defined(__APPLE__)
        SDL_Metal_DestroyView(static_cast<SDL_MetalView>(x.view));
#endif
        if (err) *err = "the GPU cannot draw in that window (its display offers none of the formats it draws in: blit's messages say more)";
        return 0;
    }
    x.id = ++next_extra_;
    extra_.push_back(x);
    return x.id;
}

void Renderer::drop_window(int id) {
    const auto it = std::find_if(extra_.begin(), extra_.end(), [&](const Extra& x) { return x.id == id; });
    if (it == extra_.end()) return;
    if (using_ == id) use_window(0);
    if (it->gpu && gpu_) blit_gpu_window_drop(gpu_, it->gpu);
#if defined(__APPLE__)
    if (it->view) SDL_Metal_DestroyView(static_cast<SDL_MetalView>(it->view));
#endif
    extra_.erase(it);
}

bool Renderer::use_window(int id) {
    if (!gpu_ || id == using_) return gpu_ != nullptr;
    SDL_Window* win = first_;
    int gpu_id = 0;
    if (id) {
        const auto it = std::find_if(extra_.begin(), extra_.end(), [&](const Extra& x) { return x.id == id; });
        if (it == extra_.end() || !it->gpu) return false;
        win = it->win;
        gpu_id = it->gpu;
    }
    release();
    if (!blit_gpu_window_use(gpu_, gpu_id)) return false;
    using_ = id;
    win_ = win;
    return true;
}

#if !defined(__APPLE__)
namespace {

// Mesa's lavapipe made the only Vulkan driver the loader sees (its
// manifest, lvp_icd*.json, where the loader looks for them); false if it is
// not installed.
bool use_lavapipe() {
    std::vector<std::string> dirs = {"/usr/share/vulkan/icd.d", "/usr/local/share/vulkan/icd.d", "/etc/vulkan/icd.d"};
    if (const char* x = std::getenv("XDG_DATA_DIRS"); x && *x)
        for (std::string_view rest = x; !rest.empty();) {
            const size_t colon = rest.find(':');
            dirs.push_back(std::string(rest.substr(0, colon)) + "/vulkan/icd.d");
            rest = colon == std::string_view::npos ? std::string_view() : rest.substr(colon + 1);
        }
    for (const std::string& d : dirs) {
        int n = 0;
        char** names = SDL_GlobDirectory(d.c_str(), "lvp_icd*.json", 0, &n);
        const std::string found = names && n > 0 ? d + "/" + names[0] : std::string();
        SDL_free(names);
        if (found.empty()) continue;
        SDL_setenv_unsafe("VK_DRIVER_FILES", found.c_str(), 1);
        SDL_setenv_unsafe("VK_ICD_FILENAMES", found.c_str(), 1);  // (the loader's older name for it)
        return true;
    }
    return false;
}

}  // namespace
#endif

// The device, for a window's view (null: offscreen only): the GPU's, or
// where its driver will not start, Mesa's lavapipe's (drawing with the CPU).
// Null if neither can be made, and why.
BlitGpu* Renderer::make_gpu(void* surface, std::string* why_out) {
    BlitGpuShaders sh{};
    const int src = BLIT_SHADERS_COMPILED ? 0 : 1;
    sh.vertex = {kVert, sizeof kVert, src};
    sh.fragment[BLIT_PIPE_TEXT] = {kText, sizeof kText, src};
    sh.fragment[BLIT_PIPE_TEXT_FX] = {kTextFx, sizeof kTextFx, src};
    sh.fragment[BLIT_PIPE_TEXT_DIM] = {kTextDim, sizeof kTextDim, src};
    sh.fragment[BLIT_PIPE_POPUP] = {kPopup, sizeof kPopup, src};
    sh.fragment[BLIT_PIPE_POPUP_FX] = {kPopupFx, sizeof kPopupFx, src};
    sh.image = {kImage, sizeof kImage, src};
    const std::string cache = cache_dir();
    char why[512] = "";
    BlitGpu* gpu = blit_gpu_create(surface, &sh, frames_in_flight_, debug_ ? 1 : 0, cache.empty() ? nullptr : cache.c_str(), why, sizeof why);
#if !defined(__APPLE__)
    // The GPU's driver would not start (none installed, a broken one, a
    // virtual machine's, a GPU it does not know): the same with lavapipe,
    // and said; else why not, and how to get it.
    if (!gpu && !software_) {
        gpu_failed_ = why;
        if (use_lavapipe()) {
            SDL_setenv_unsafe("BLIT_SOFTWARE", "1", 1);
            gpu = blit_gpu_create(surface, &sh, frames_in_flight_, debug_ ? 1 : 0, cache.empty() ? nullptr : cache.c_str(), why, sizeof why);
            software_ = gpu != nullptr;
            if (gpu) std::fprintf(stderr, "blit: the GPU could not be used (%s): drawing with the CPU (lavapipe) instead; --software does so from the start\n", gpu_failed_.c_str());
            else std::snprintf(why, sizeof why, "%s; and with lavapipe, drawing with the CPU: %s", gpu_failed_.c_str(), std::string(why).c_str());
        } else {
            std::snprintf(why, sizeof why, "%s. To draw with the CPU instead, install Mesa's lavapipe (mesa-vulkan-drivers on Debian, Ubuntu and Fedora; vulkan-swrast on Arch)",
                          gpu_failed_.c_str());
        }
    }
#endif
    if (!gpu && why_out) *why_out = why;
    return gpu;
}

bool Renderer::init(SDL_Window* win, int frames_in_flight, bool debug, std::string* err) {
    void* surface = nullptr;
#if defined(__APPLE__)
    if (win) {
        view_ = SDL_Metal_CreateView(win);
        if (!view_) {
            if (err) *err = std::string("cannot make a Metal view: ") + SDL_GetError();
            return false;
        }
        surface = SDL_Metal_GetLayer(static_cast<SDL_MetalView>(view_));
    }
#else
    surface = win;  // (the Vulkan side makes the window's surface itself)
#endif
    // Frames under way at once: two for a window (the display sets the pace,
    // and fewer waiting means less delay), three offscreen, where the GPU
    // sets it and would otherwise wait between frames for the CPU to hear
    // that one has finished.
    if (frames_in_flight <= 0) frames_in_flight = win ? 2 : 3;
    frames_in_flight_ = frames_in_flight;
    debug_ = debug;
    surface_ = surface;
#if !defined(__APPLE__)
    // Drawing with the CPU, asked for (--software, BLIT_SOFTWARE=1): Mesa's
    // lavapipe, the only Vulkan driver the loader is shown (else the drivers
    // there are, a CPU's first: gpu_vulkan.cpp's pick_device).
    const char* asked = std::getenv("BLIT_SOFTWARE");
    software_ = asked && *asked && std::strcmp(asked, "0") != 0;
    if (software_ && !use_lavapipe()) std::fprintf(stderr, "blit: --software: lavapipe (Mesa's Vulkan driver for the CPU) is not installed; a CPU's driver is looked for among the rest\n");
#endif
    std::string why;
    gpu_ = make_gpu(surface, &why);
    if (!gpu_) {
        if (err) *err = why;
        return false;
    }
    win_ = first_ = win;
    return true;
}

void Renderer::test_lose() {
    if (gpu_) blit_gpu_test_lose(gpu_);
}

// The device gone (lost, or taken as lost): destroyed, and made again as
// it was. Whatever was under way is let go: the old device's resources are
// freed with it (a lost device frees them at once, waiting for nothing).
bool Renderer::recover(std::string* err) {
    if (drawing_) {
        if (err) *err = "not while a frame is being made";
        return false;
    }
    acquired_ = false;
    if (gpu_) blit_gpu_destroy(gpu_);
    gpu_ = nullptr;
    // Every picture id given so far is of the device gone.
    pict_base_ = pict_top_;
    std::string why;
    gpu_ = make_gpu(surface_, &why);
    if (!gpu_) {
        if (err) *err = why;
        return false;
    }
    ++device_gen_;
    for (Extra& x : extra_) x.gpu = blit_gpu_window_add(gpu_, x.surface);
    using_ = 0;
    win_ = first_;
    if (present_ >= 0) blit_gpu_set_present(gpu_, present_);
    if (images_) blit_gpu_set_images(gpu_, images_);
    if (off_w_ > 0 && !blit_gpu_set_offscreen(gpu_, off_w_, off_h_)) off_w_ = off_h_ = 0;
    // The atlas as it was (the frame font's, with its pages), and all its
    // glyphs and colour glyphs sent again.
    if (base_) {
        Font& f = *base_;
        if (!blit_gpu_set_atlas(gpu_, atlas_w_, atlas_h_) || !blit_gpu_set_colours(gpu_, f.atlas_w(), f.colour_h())) {
            if (err) *err = "atlas texture creation failed";
            return false;
        }
        if (pages_.empty()) blit_gpu_atlas_rows(gpu_, f.pixels(), 0, f.atlas_h());
        else upload_pages(true, nullptr);
        if (f.colour_h() > 0 && f.colour_atlas()) blit_gpu_colour_rows(gpu_, f.colour_atlas(), 0, f.colour_h());
    }
    return true;
}

bool Renderer::set_present_mode(int mode) {
    if (!gpu_ || !win_) return false;
    // (Metal has no mailbox: the caller falls back to vsync.)
    const int want = mode == kImmediate ? BLIT_PRESENT_IMMEDIATE : mode == kMailbox ? BLIT_PRESENT_MAILBOX : BLIT_PRESENT_VSYNC;
    if (!blit_gpu_set_present(gpu_, want)) return false;
    present_ = want;
    return true;
}

void Renderer::set_images(int n) {
    if (!gpu_ || !win_ || n == images_) return;
    if (blit_gpu_set_images(gpu_, n)) images_ = n;
}

// A device's id for a picture, as the renderer gives it out (above every
// id a device gone had).
u32 Renderer::pict_ours(u32 gpu_id) {
    if (!gpu_id) return 0;
    const u32 id = gpu_id + pict_base_;
    pict_top_ = std::max(pict_top_, id);
    return id;
}

u32 Renderer::image_add(const u8* rgba, int w, int h, bool mips) {
    if (!gpu_) return 0;
    return pict_ours(mips ? blit_gpu_image_add(gpu_, rgba, w, h) : blit_gpu_image_add_flat(gpu_, rgba, w, h));
}

bool Renderer::image_update(u32 id, int x, int y, int w, int h, const u8* rgba) {
    return gpu_ && pict_gpu(id) && blit_gpu_image_update(gpu_, pict_gpu(id), x, y, w, h, rgba) != 0;
}

void Renderer::image_drop(u32 id) {
    if (gpu_ && pict_gpu(id)) blit_gpu_image_drop(gpu_, pict_gpu(id));
}

bool Renderer::set_font(Font& font, std::string* err) {
    if (!gpu_ || !blit_gpu_set_atlas(gpu_, font.atlas_w(), font.atlas_h()) || !blit_gpu_set_colours(gpu_, font.atlas_w(), font.colour_h())) {
        if (err) *err = "atlas texture creation failed";
        return false;
    }
    base_ = &font;
    pages_.clear();
    atlas_ = {};
    atlas_w_ = font.atlas_w(), atlas_h_ = font.atlas_h();
    return true;
}

// ---------------------------------------------------------------- the atlas's pages

// A view drawn in a page's font: the cells of its notes and inserts (made
// in the frame's font, as everything laid over the text is) put in that
// font, in copies the spec points at for this frame.
void Renderer::translate_notes(const Font& from, Font& to, GridSpec& g) {
    size_t n = 0;
    for (const GridNote& x : g.notes) n += x.count;
    for (const GridNote& x : g.inserts) n += x.count;
    if (!n) return;
    note_cells_tr_.resize(n);
    size_t at = 0;
    auto copy = [&](std::span<const GridNote> in, std::vector<GridNote>& out) {
        out.assign(in.begin(), in.end());
        for (GridNote& x : out) {
            u32* c = note_cells_tr_.data() + at;
            for (u32 k = 0; k < x.count; ++k) c[k] = to.translate(from, x.cells[k]);
            x.cells = c;
            at += x.count;
        }
        return std::span<const GridNote>(out);
    };
    if (!g.notes.empty()) g.notes = copy(g.notes, notes_tr_);
    if (!g.inserts.empty()) g.inserts = copy(g.inserts, inserts_tr_);
}

namespace {
constexpr int kMaxAtlas = 16384;  // (rows of the texture: what every GPU blit runs on has)
}

const Renderer::Page* Renderer::page_of(const Font* f) const {
    for (const Page& p : pages_)
        if (p.font == f) return &p;
    return nullptr;
}

// Each font's page starts on a row of its own cells (so that its slots,
// moved by whole rows, land on it), under the frame font's glyphs and the
// pages before it; the texture is as wide as the widest.
bool Renderer::set_pages(std::span<Font* const> fonts, std::string* err) {
    if (!gpu_ || !base_) return false;
    if (drawing_) {  // (a script's call from inside a frame's layout: the frame has the pages it began with)
        if (err) *err = "not while a frame is being made";
        return false;
    }
    std::vector<Page> next;
    int w = base_->atlas_w(), y = base_->atlas_h();
    for (Font* f : fonts) {
        if (!f || f == base_ || std::ranges::any_of(next, [&](const Page& p) { return p.font == f; })) continue;
        const int ch = f->cell_h();
        y = (y + ch - 1) / ch * ch;
        const u32 add = static_cast<u32>(y / ch) << f->atlas_shift();
        const u32 end = add + (static_cast<u32>(f->atlas_h() / ch) << f->atlas_shift());  // (one past its last slot, moved)
        if (y + f->atlas_h() > kMaxAtlas || end > 0x10000) {
            if (err) *err = "the glyph atlas has no room for another text size";
            return false;
        }
        next.push_back({f, y, add});
        y += f->atlas_h();
        w = std::max(w, f->atlas_w());
    }
    const bool same = next.size() == pages_.size() &&
                      std::equal(next.begin(), next.end(), pages_.begin(), [](const Page& a, const Page& b) { return a.font == b.font && a.y0 == b.y0; });
    if (same) return true;
    if (next.empty()) {  // (the frame font's alone again: as set_font left it, with the glyphs it has)
        if (!blit_gpu_set_atlas(gpu_, base_->atlas_w(), base_->atlas_h())) {
            if (err) *err = "atlas texture creation failed";
            return false;
        }
        pages_.clear();
        atlas_ = {};
        atlas_w_ = base_->atlas_w(), atlas_h_ = base_->atlas_h();
        int y0, y1;
        base_->take_dirty(&y0, &y1);
        blit_gpu_atlas_rows(gpu_, base_->pixels(), 0, atlas_h_);
        return true;
    }
    if (!blit_gpu_set_atlas(gpu_, w, y)) {
        if (err) *err = "atlas texture creation failed";
        blit_gpu_set_atlas(gpu_, atlas_w_, atlas_h_);  // (as it was; its rows sent again below)
        upload_pages(true, nullptr);
        return false;
    }
    pages_ = std::move(next);
    atlas_w_ = w, atlas_h_ = y;
    atlas_.assign(static_cast<size_t>(w) * static_cast<size_t>(y), 0);
    upload_pages(true, nullptr);
    return true;
}

// The rows of the frame font's glyphs and of each page's that changed (all
// of them: every row), copied into the texture's pixels and sent.
void Renderer::upload_pages(bool all, bool* changed) {
    if (pages_.empty()) {
        if (all && base_) blit_gpu_atlas_rows(gpu_, base_->pixels(), 0, base_->atlas_h());
        return;
    }
    int lo = atlas_h_, hi = 0;
    auto copy = [&](Font& f, int at) {
        int y0 = 0, y1 = 0;
        const bool dirty = f.take_dirty(&y0, &y1);
        if (all) y0 = 0, y1 = f.atlas_h();
        else if (!dirty) return;
        const size_t fw = static_cast<size_t>(f.atlas_w()), tw = static_cast<size_t>(atlas_w_);
        for (int r = y0; r < y1; ++r) std::memcpy(atlas_.data() + static_cast<size_t>(at + r) * tw, f.pixels() + static_cast<size_t>(r) * fw, fw);
        lo = std::min(lo, at + y0), hi = std::max(hi, at + y1);
    };
    copy(*base_, 0);
    for (const Page& p : pages_) copy(*p.font, p.y0);
    if (hi > lo) blit_gpu_atlas_rows(gpu_, atlas_.data(), lo, hi);
    if (changed) *changed = hi > lo;
}

bool Renderer::set_offscreen(int w, int h) {
    off_w_ = off_h_ = 0;
    if (!gpu_ || !blit_gpu_set_offscreen(gpu_, w, h)) return false;
    if (w > 0 && h > 0) off_w_ = w, off_h_ = h;
    return true;
}

Renderer::Result Renderer::acquire() {
    if (!gpu_) return kLost;
    if (acquired_) return kDrawn;
    int want_w = 0, want_h = 0;
    if (win_ && !off_w_) SDL_GetWindowSizeInPixels(win_, &want_w, &want_h);
    acq_times_ = {};
    const int began = blit_gpu_begin(gpu_, want_w, want_h, &acq_w_, &acq_h_, &acq_times_);
    if (began == BLIT_FRAME_SKIPPED) return kSkipped;  // minimized or otherwise not presentable right now
    if (began == BLIT_FRAME_LOST) return kLost;
    if (began != BLIT_FRAME_DRAWN) return kFailed;
    acquired_ = true;
    return kDrawn;
}

void Renderer::release() {
    if (!acquired_) return;
    acquired_ = false;
    blit_gpu_cancel(gpu_);
}

u64 Renderer::presented() const { return gpu_ ? blit_gpu_presented(gpu_) : 0; }

std::span<const BlitGpuShown> Renderer::shown() {
    return {shown_, gpu_ ? static_cast<size_t>(blit_gpu_shown(gpu_, shown_, static_cast<int>(std::size(shown_)))) : 0};
}

// The colour emoji on show (see Font::Colour), noted (the text shader
// draws them, from the colour atlas: none costs a draw of its own): each
// over its cells, in the text views (only rows the fill saw a
// pictograph in) and in the boxes (a row whose largest slot is below every
// colour one is passed over), each kept to its view or box.
void Renderer::find_emoji(Font& font, const FrameDesc& fd, const u32* cells, const u32* view_base, const u32* row_base) {
    emoji_.clear();
    std::fill(std::begin(view_colour_), std::end(view_colour_), false);
    if (!font.has_colour()) return;
    const float cw = static_cast<float>(font.cell_w()), ch = static_cast<float>(font.cell_h());
    const u32 lowest = font.colour_lowest();
    auto add = [&](u32 slot, float x, float y, const int clip[4], u32 after, float opacity) {
        if (font.colour_mark(slot) == 2) --slot, x -= cw;  // (the second cell of one whose first is out of view)
        const Font::Colour* c = font.colour(slot);
        if (!c) return;
        PictureDraw pd;  // (a record of it, for the tests: the text shader draws it from the colour atlas)
        pd.image = 0;
        pd.rect[0] = x, pd.rect[1] = y, pd.rect[2] = x + static_cast<float>(c->w), pd.rect[3] = y + static_cast<float>(c->h);
        std::memcpy(pd.clip, clip, sizeof pd.clip);
        pd.after = after;
        pd.opacity = opacity;
        pd.clear = true;
        emoji_.push_back(pd);
    };
    auto row = [&](const u32* r, u32 cols, float x0, float y, const int clip[4], u32 after, float opacity) {
        for (u32 c = 0; c < cols; ++c) {
            const u32 slot = r[c] & 0xFFFF;
            if (slot < lowest) continue;
            const u8 m = font.colour_mark(slot);
            if (!m || (m == 2 && c > 0 && font.colour_mark(r[c - 1] & 0xFFFF) == 1)) continue;  // (a second cell: its first drew it)
            add(slot, x0 + static_cast<float>(c) * cw, y, clip, after, opacity);
        }
    };
    for (u32 i = 0; i < fd.view_count; ++i) {
        const TextView& v = fd.views[i];
        if (!v.buf || !v.grid.cols || (v.font && page_of(v.font))) continue;  // (a page's font has no colour glyphs)
        const int clip[4] = {v.x, v.y, v.x + v.w, v.y + v.h};
        const size_t before = emoji_.size();
        for (u32 r = 0; r < v.grid.rows; ++r)
            if (pict_rows_[row_base[i] + r])
                row(cells + view_base[i] + static_cast<size_t>(r) * v.grid.cols, v.grid.cols, static_cast<float>(v.x) - v.origin[0],
                    static_cast<float>(v.y) + static_cast<float>(r) * ch - v.origin[1], clip, 0, 1 - v.dim);
        view_colour_[i] = emoji_.size() > before;  // (its text shader has to draw colour glyphs)
    }
    for (u32 i = 0; i < fd.popup_count; ++i) {
        const Popup& p = fd.popups[i];
        if (!p.cells || p.opacity <= 0 || (p.font && page_of(p.font))) continue;
        const int clip[4] = {p.x, p.y, p.x + p.w, p.y + p.h};
        for (u32 r = 0; r < p.rows; ++r) {
            const u32* cells_row = p.cells + static_cast<size_t>(r) * p.cols;
            u32 top = 0;
            for (u32 c = 0; c < p.cols; ++c) top = std::max(top, cells_row[c] & 0xFFFF);
            if (top >= lowest)
                row(cells_row, p.cols, static_cast<float>(p.x + p.pad_x), static_cast<float>(p.y + p.pad_y) + static_cast<float>(r) * ch, clip, i + 1, p.opacity);
        }
    }
}

// The frame description as a fresh one is, for the next layout: of each
// array, what the last frame used set back (and one more: an element a
// layout began to write and did not count), the rest as it was left, unused.
void Renderer::fd_reset() {
    FrameDesc& fd = *fd_;
    static const TextView kView{};
    static const Popup kNoPopup{};
    static const PictureDraw kPicture{};
    static const FrameDesc* const kFresh = new FrameDesc;  // (its scalars and theme)
    const u32 views = std::min(std::max(fd_views_, fd.view_count) + 1, kMaxViews);
    const u32 popups = std::min(std::max(fd_popups_, fd.popup_count) + 1, kMaxPopups);
    const u32 pictures = std::min(std::max(fd_pictures_, fd.picture_count) + 1, kMaxPictures);
    std::fill_n(std::begin(fd.views), views, kView);
    std::fill_n(std::begin(fd.popups), popups, kNoPopup);
    std::fill_n(std::begin(fd.pictures), pictures, kPicture);
    paint_forget(fd.views, views), paint_forget(fd.popups, popups), paint_forget(fd.pictures, pictures);
    fd.view_count = fd.popup_count = fd.picture_count = 0;
    fd.guide_px = kFresh->guide_px;
    fd.scale = kFresh->scale;
    std::memcpy(fd.squiggle, kFresh->squiggle, sizeof fd.squiggle);
    fd.theme = kFresh->theme;
    fd_views_ = fd_popups_ = fd_pictures_ = 0;
}

#if BLIT_DEV
namespace {

// (As gpu.h has them, to look for.)
const char* pipe_name(u32 pipe) {
    switch (pipe) {
    case BLIT_PIPE_TEXT: return "BLIT_PIPE_TEXT";
    case BLIT_PIPE_TEXT_FX: return "BLIT_PIPE_TEXT_FX";
    case BLIT_PIPE_TEXT_DIM: return "BLIT_PIPE_TEXT_DIM";
    case BLIT_PIPE_POPUP: return "BLIT_PIPE_POPUP";
    case BLIT_PIPE_POPUP_FX: return "BLIT_PIPE_POPUP_FX";
    case BLIT_PIPE_POPUP_BLEND: return "BLIT_PIPE_POPUP_BLEND";
    case BLIT_PIPE_IMAGE: return "BLIT_PIPE_IMAGE";
    case BLIT_PIPE_IMAGE_SOLID: return "BLIT_PIPE_IMAGE_SOLID";
    default: return "?";
    }
}

}  // namespace

// What the frame is to draw, for the inspector (paintindex.hpp): each view,
// box and picture of its description, with the line that asked for it, and
// the cells of the first two, before any of it is made into draws.
void Renderer::note_paint(Font& font, const FrameDesc& fd, const u32* cells, const u32* view_base, int w, int h) {
    PaintIndex& p = paint_->building();
    const PaintRect window{0, 0, w, h};
    auto grid = [&](PaintOp& o, const Font& f, int x, int y, u32 cols, u32 rows) {
        o.cols = cols, o.rows = rows;
        o.cell_w = f.cell_w(), o.cell_h = f.cell_h();
        o.grid_x = x, o.grid_y = y;
        o.font = f.path(), o.font_px = static_cast<float>(f.px());
        o.code = true;
    };
    paint_views_.assign(fd.view_count, -1);
    for (u32 i = 0; i < fd.view_count; ++i) {
        const TextView& v = fd.views[i];
        const Font& f = v.font && page_of(v.font) ? *v.font : font;
        PaintOp o;
        o.kind = PaintKind::kView;
        o.at = fd.views.site(i);
        o.bounds = {v.x, v.y, v.x + v.w, v.y + v.h};
        o.clip = window;
        o.layer = v.after;
        o.solid = true;
        grid(o, f, v.x - static_cast<int>(std::floor(v.origin[0])), v.y - static_cast<int>(std::floor(v.origin[1])), v.grid.cols, v.grid.rows);
        std::memcpy(o.ink, fd.theme.bg, sizeof o.ink);
        const int at = paint_views_[i] = p.add(std::move(o));
        p.cells(at, cells + view_base[i], nullptr, nullptr, [&](u32 c) { return f.slot_char(c); });
    }
    paint_boxes_.assign(fd.popup_count, -1);
    for (u32 i = 0; i < fd.popup_count; ++i) {
        if (p.own_popup(i)) continue;
        const Popup& b = fd.popups[i];
        const Font& f = b.font && page_of(b.font) ? *b.font : font;
        const Font& made = b.own_cells ? f : font;  // (the font its cells' slots are of)
        PaintOp o;
        o.kind = PaintKind::kBox;
        o.at = fd.popups.site(i);
        o.bounds = {b.x, b.y, b.x + b.w, b.y + b.h};
        o.clip = (b.radius > 0 || b.opacity < 1) && b.clip[2] > b.clip[0] && b.clip[3] > b.clip[1] ? PaintRect{b.clip[0], b.clip[1], b.clip[2], b.clip[3]} : window;
        o.layer = i;
        o.opacity = b.opacity, o.radius = b.radius;
        o.solid = b.opacity >= 1;
        o.pad_x = b.pad_x, o.pad_y = b.pad_y;
        grid(o, f, b.x + b.pad_x, b.y + b.pad_y, b.cols, b.rows);
        std::memcpy(o.ink, b.bg ? b.bg : fd.theme.popup_bg, sizeof o.ink);
        const int at = paint_boxes_[i] = p.add(std::move(o));
        // (A box whose words the UI face draws over its cells has had them cleared: those are pictures.)
        if (b.cells) p.cells(at, b.cells, b.sites, b.palette ? b.palette : fd.theme.palette[0], [&](u32 c) { return made.slot_char(c); });
    }
    // The pictures, each at its turn: by the boxes under it, those after the
    // same one in the order they were asked for (draw() puts them so next).
    std::vector<std::pair<u32, u32>> turns;
    turns.reserve(fd.picture_count);
    for (u32 i = 0; i < fd.picture_count; ++i) turns.emplace_back(fd.pictures[i].after, i);
    std::ranges::sort(turns);
    paint_pictures_.assign(fd.picture_count, -1);
    for (size_t turn = 0; turn < turns.size(); ++turn) {
        const u32 i = turns[turn].second;
        if (p.own_picture(i)) continue;
        const PictureDraw& pd = fd.pictures[i];
        PaintOp o;
        o.at = fd.pictures.site(i);
        o.bounds = {static_cast<int>(std::floor(pd.rect[0])), static_cast<int>(std::floor(pd.rect[1])), static_cast<int>(std::ceil(pd.rect[2])), static_cast<int>(std::ceil(pd.rect[3]))};
        o.clip = {pd.clip[0], pd.clip[1], pd.clip[2], pd.clip[3]};
        o.layer = std::min(pd.after, fd.popup_count);
        o.opacity = pd.opacity, o.radius = pd.radius;
        o.solid = pd.opacity >= 1 && !pd.clear;
        o.picture = pd.image;
        if (const PaintLabel* l = p.label_of(i)) {
            o.kind = l->kind;
            o.text = l->text, o.font = l->font, o.font_px = l->font_px, o.bold = l->bold, o.code = l->code;
            std::memcpy(o.ink, l->ink, sizeof o.ink);
        }
        paint_pictures_[turn] = p.add(std::move(o));
    }
}
#endif

Renderer::Result Renderer::draw(Font& font, LayoutFn layout, FrameStats* stats) {
    const u64 t0 = now_ns();
    if (!gpu_) return kLost;
    if (drawing_) return kSkipped;  // (asked again from inside a frame: its description is the one being made)
    // The frame's font: the one the atlas is made for, or one with a page of
    // it (a window on a display of another scale draws in a font of that
    // scale: App::window_font), whose cells are then moved onto its page.
    if (base_ && &font != base_ && !page_of(&font)) return kFailed;
    const Page* const frame_page = base_ && &font != base_ ? page_of(&font) : nullptr;
    Font& colour_font = base_ ? *base_ : font;  // (the colour atlas is the atlas font's)
    struct Drawing {
        bool& on;
        explicit Drawing(bool& b) : on(b) { on = true; }
        ~Drawing() { on = false; }
    } drawing(drawing_);
    // The memory of a frame, and the image of the window to draw into
    // (waited for here, before the layout, so that what is drawn is as
    // fresh as it can be), unless acquire() has waited for them already.
    const bool early = acquired_;
    BlitGpuTimes gt = acq_times_;
    int iw = acq_w_, ih = acq_h_;
    acquired_ = false;
    if (!early) {
        int want_w = 0, want_h = 0;
        if (win_ && !off_w_) SDL_GetWindowSizeInPixels(win_, &want_w, &want_h);
        gt = {};
        const int began = blit_gpu_begin(gpu_, want_w, want_h, &iw, &ih, &gt);
        if (began == BLIT_FRAME_SKIPPED) return kSkipped;  // minimized or otherwise not presentable right now
        if (began == BLIT_FRAME_LOST) return kLost;
        if (began != BLIT_FRAME_DRAWN) return kFailed;
    }
    const u32 w = static_cast<u32>(iw), h = static_cast<u32>(ih);
    const u64 wait = early ? 0 : gt.target_ns;  // (waited in this call)
    const u64 t_begin = now_ns();

    // The layout is asked again if the glyph atlas let go of glyphs while
    // the cells were being made (it filled up: its least recently used
    // rows, or all of it), since slots handed out before that may be gone.
    // The second time the atlas is held: it lets go only of rows no glyph
    // of this frame is in, and never starts over, so a screen that needs
    // more glyphs than it has shows boxes for the rest, never a glyph in a
    // slot another took.
    FrameDesc& fd = *fd_;
    u32 text_total = 0, total = 0;
    u32* cells = nullptr;  // the frame's cells, in the memory the GPU reads them from
    u32 view_base[kMaxViews] = {};  // where each view's cells start in the buffer
    u32 row_base[kMaxViews] = {};   // and its rows in pict_rows_
    u64 fill_ns = 0, layout_ns = 0;
    // (Each font with a page of the atlas likewise: a zoomed split's.)
    u32 page_gens[16] = {};
    const size_t paged = std::min<size_t>(pages_.size(), std::size(page_gens));
    auto pages_moved = [&] {
        for (size_t k = 0; k < paged; ++k)
            if (pages_[k].font->generation() != page_gens[k]) return true;
        return false;
    };
    font.frame_tick();  // (a frame of its own for each font: whose rows it uses, see Font::frame_tick)
    for (size_t k = 0; k < paged; ++k) pages_[k].font->frame_tick();
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt > 0) font.hold_atlas(true);
        for (size_t k = 0; k < paged; ++k) {
            if (attempt > 0) pages_[k].font->hold_atlas(true);
            page_gens[k] = pages_[k].font->generation();
        }
        const u32 gen = font.generation();
        fd_reset();
#if BLIT_DEV
        fd.noting = nullptr;
        if (paint_) fd.noting = &paint_->building(), fd.noting->begin(static_cast<int>(w), static_cast<int>(h));
#endif
        const u64 l0 = now_ns();
        layout(static_cast<int>(w), static_cast<int>(h), fd);
        layout_ns += now_ns() - l0;
        fd.view_count = std::min(fd.view_count, kMaxViews);
        fd.popup_count = std::min(fd.popup_count, kMaxPopups);
        fd.picture_count = std::min(fd.picture_count, kMaxPictures);
        fd_views_ = fd.view_count, fd_popups_ = fd.popup_count, fd_pictures_ = fd.picture_count;
        text_total = 0;
        u32 rows_total = 0;
        for (u32 i = 0; i < fd.view_count; ++i) {
            view_base[i] = text_total;
            text_total += fd.views[i].grid.cols * fd.views[i].grid.rows;
            row_base[i] = rows_total;
            rows_total += fd.views[i].grid.rows;
        }
        pict_rows_.assign(rows_total, 0);
        total = text_total;
        for (u32 i = 0; i < fd.popup_count; ++i) total += fd.popups[i].cols * fd.popups[i].rows;
        if (text_total == 0 || !(cells = blit_gpu_cells(gpu_, total))) {
            blit_gpu_cancel(gpu_);
            return kFailed;
        }
        const u64 t1 = now_ns();
        for (u32 i = 0; i < fd.view_count; ++i) {
            const TextView& v = fd.views[i];
            if (!v.buf || !v.grid.cols || !v.grid.rows) continue;
            // (A zoomed split's view: its own font, if it has its page.)
            Font& vf = v.font && page_of(v.font) ? *v.font : font;
            u32* const view_cells = cells + view_base[i];
            // (Rows left empty above the first line, while the view is pulled
            // down past the top, are no part of the text: it starts under them.)
            GridSpec text = v.grid;
            const u32 blank = std::min(v.blank_rows, text.rows);
            text.rows -= blank;
            u32* const text_cells = view_cells + static_cast<size_t>(blank) * text.cols;
            text.pict_rows = pict_rows_.data() + row_base[i] + blank;
            if (!text.inserts.empty() && text.first_col > 0 && !text.row_cols && insert_starts(text, insert_starts_)) text.row_cols = insert_starts_.data();
            std::memset(view_cells, 0, static_cast<size_t>(blank) * text.cols * sizeof(u32));
            if (&vf != &font) translate_notes(font, vf, text);
            AnchorCache* const anchors = v.anchors ? v.anchors : &anchors_;
            fill_grid(*v.buf, vf, text, text_cells, anchors);
            if (text.guide_step) guide_grid(*v.buf, text, text_cells, v.guides ? *v.guides : guides_);
            if (text.whitespace) whitespace_grid(*v.buf, vf, text, text_cells, anchors);
            if (!text.masks.empty()) mask_grid(*v.buf, vf, text, text_cells, anchors);
            if (!text.decos.empty() || !text.notes.empty()) decorate_grid(text, text_cells);
            if (!text.inserts.empty()) insert_notes(text, text_cells);
            if (!text.shown.empty()) shown_grid(text, text_cells);
            if (v.sel_radius > 0) round_selection(text, text_cells);
            // Flag the cells under the cursor, the scroll thumb and a tint (see the shader).
            auto mark = [&](const float* r) {
                if (r[2] <= r[0] || r[3] <= r[1] || r[2] <= 0 || r[3] <= 0) return;
                const float cw = static_cast<float>(vf.cell_w()), ch = static_cast<float>(vf.cell_h());
                // Rectangles are in window pixels; the grid starts at the view's corner.
                const float left = static_cast<float>(v.x), top = static_cast<float>(v.y);
                if (r[2] <= left || r[3] <= top) return;
                // Cell index of a pixel offset, clamped before it becomes unsigned. The end is
                // exclusive and rounded up, so a rectangle that ends part way into a pixel
                // still flags the cell under that last, half covered pixel.
                if ((r[0] - left + v.origin[0]) / cw >= static_cast<float>(v.grid.cols) || (r[1] - top + v.origin[1]) / ch >= static_cast<float>(v.grid.rows)) return;
                auto cell_at = [](float px, float size, u32 last) { return static_cast<u32>(std::clamp(px / size, 0.0f, static_cast<float>(last))); };
                const u32 c0 = cell_at(r[0] - left + v.origin[0], cw, v.grid.cols - 1);
                const u32 c1 = cell_at(std::ceil(r[2] - left + v.origin[0]) - 1, cw, v.grid.cols - 1);
                const u32 r0 = cell_at(r[1] - top + v.origin[1], ch, v.grid.rows - 1);
                const u32 r1 = cell_at(std::ceil(r[3] - top + v.origin[1]) - 1, ch, v.grid.rows - 1);
                for (u32 y = r0; y <= r1; ++y)
                    for (u32 x = c0; x <= c1; ++x) view_cells[static_cast<size_t>(y) * v.grid.cols + x] |= kCellOverlay;
            };
            mark(v.cursor);
            mark(v.thumb);
            mark(v.tint);
        }
        fill_ns += now_ns() - t1;
        // Popup cells follow the text's in the same buffer.
        u32 at = text_total;
        for (u32 i = 0; i < fd.popup_count; ++i) {
            const u32 n = fd.popups[i].cols * fd.popups[i].rows;
            if (Font* pf = fd.popups[i].font; pf && pf != &font && !fd.popups[i].own_cells && page_of(pf)) [[unlikely]] {  // (a zoomed split's line numbers: in its font)
                for (u32 k = 0; k < n; ++k) cells[at + k] = pf->translate(font, fd.popups[i].cells[k]);
            } else if (n > 0) {  // (one with no cell may have no cells to point to)
                std::memcpy(cells + at, fd.popups[i].cells, static_cast<size_t>(n) * sizeof(u32));
            }
            if (fd.popups[i].pill > 0) mark_runs(cells + at, fd.popups[i].cols, fd.popups[i].rows);
            at += n;
        }
        if (font.generation() == gen && !pages_moved()) break;
    }
    font.hold_atlas(false);
    for (size_t k = 0; k < paged; ++k) pages_[k].font->hold_atlas(false);
    // Each font's rows the frame's cells are in, used in this frame (the
    // ones kept from an earlier frame too): the last its atlas lets go of.
    for (u32 i = 0; i < fd.view_count; ++i) {
        Font& vf = fd.views[i].font && page_of(fd.views[i].font) ? *fd.views[i].font : font;
        vf.touch(cells + view_base[i], static_cast<size_t>(fd.views[i].grid.cols) * fd.views[i].grid.rows);
    }
    for (u32 i = 0, at = text_total; i < fd.popup_count; ++i) {
        const u32 n = fd.popups[i].cols * fd.popups[i].rows;
        Font& pf = fd.popups[i].font && page_of(fd.popups[i].font) ? *fd.popups[i].font : font;
        pf.touch(cells + at, n);
        at += n;
    }
    find_emoji(font, fd, cells, view_base, row_base);
    if (keep_view_ >= 0 && static_cast<u32>(keep_view_) < fd.view_count) [[unlikely]] {  // (the tests')
        const GridSpec& g = fd.views[keep_view_].grid;
        kept_.assign(cells + view_base[keep_view_], cells + view_base[keep_view_] + static_cast<size_t>(g.cols) * g.rows);
        kept_cols_ = g.cols;
    }
#if BLIT_DEV
    if (paint_) note_paint(font, fd, cells, view_base, static_cast<int>(w), static_cast<int>(h));
#endif
    // The cells of views and boxes in a font with a page: their slots moved
    // onto it (blank ones left as they are, which the shader passes over).
    if (!pages_.empty()) [[unlikely]] {
        auto move = [](u32* c, size_t n, u32 add) {
            for (size_t k = 0; k < n; ++k)
                if ((c[k] & 0xFFFFu) > 32u) c[k] += add;
        };
        for (u32 i = 0; i < fd.view_count; ++i)
            if (const Page* pg = fd.views[i].font && fd.views[i].font != &font ? page_of(fd.views[i].font) : frame_page)
                move(cells + view_base[i], static_cast<size_t>(fd.views[i].grid.cols) * fd.views[i].grid.rows, pg->add);
        u32 at = text_total;
        for (u32 i = 0; i < fd.popup_count; ++i) {
            const u32 n = fd.popups[i].cols * fd.popups[i].rows;
            if (const Page* pg = fd.popups[i].font && fd.popups[i].font != &font ? page_of(fd.popups[i].font) : frame_page) move(cells + at, n, pg->add);
            at += n;
        }
    }
    const u64 t2 = now_ns();

    // The cells are where the GPU reads them already. Glyphs drawn into the
    // atlas since the last frame go with this one.
    int y0, y1;
    bool atlas_changed = false;
    if (pages_.empty()) {
        atlas_changed = font.take_dirty(&y0, &y1);
        if (atlas_changed) blit_gpu_atlas_rows(gpu_, font.pixels(), y0, y1);
    } else {
        upload_pages(false, &atlas_changed);
    }
    if (colour_font.take_colour_dirty(&y0, &y1)) blit_gpu_colour_rows(gpu_, colour_font.colour_atlas(), y0, y1);  // (a new emoji: rare)
    const u64 t3 = now_ns();

    Uniforms u{};
    std::memcpy(u.bg, fd.theme.bg, sizeof u.bg);
    std::memcpy(u.fg, fd.theme.fg, sizeof u.fg);
    std::memcpy(u.sel, fd.theme.sel, sizeof u.sel);
    std::memcpy(u.cur_color, fd.theme.cursor, sizeof u.cur_color);
    std::memcpy(u.thumb_color, fd.theme.thumb, sizeof u.thumb_color);
    std::memcpy(u.palette, fd.theme.palette, sizeof u.palette);
    std::memcpy(u.tint_color, fd.theme.tint, sizeof u.tint_color);
    // A view's or a box's cell, and its font's slots per row: the frame
    // font's, or that of the font whose page it is drawn from (which has no
    // colour glyphs: no slot of it is taken for one).
    const bool paged_atlas = !pages_.empty();
    auto metrics = [&](Uniforms& b, const Font* f) {
        const Font& m = f && page_of(f) ? *f : font;
        b.cell[0] = static_cast<float>(m.cell_w());
        b.cell[1] = static_cast<float>(m.cell_h());
        b.inv_cell[0] = 1.0f / b.cell[0];
        b.inv_cell[1] = 1.0f / b.cell[1];
        b.atlas_shift = m.atlas_shift();
        b.colour_at[0] = &m == &colour_font ? colour_font.colour_base() : 0x10000u;
    };
    metrics(u, nullptr);
    u.inv_atlas[0] = 1.0f / static_cast<float>(paged_atlas ? atlas_w_ : font.atlas_w());
    u.inv_atlas[1] = 1.0f / static_cast<float>(paged_atlas ? atlas_h_ : font.atlas_h());
    u.colour_inv[0] = 1.0f / static_cast<float>(colour_font.atlas_w());
    u.colour_inv[1] = 1.0f / static_cast<float>(std::max(1, colour_font.colour_h()));
    u.colour_at[1] = colour_font.colour_row0();
    u.guide[0] = fd.guide_px;
    std::memcpy(u.squiggle, fd.squiggle, sizeof u.squiggle);
    u.fx[2] = fd.scale;
    u.inset[2] = 1;

    // The draws, each with the pipeline and the uniforms it was given last
    // (the backend makes them into commands).
    uniforms_.clear();
    draws_.clear();
    // (Of the inspector's, in a Debug build: the draws since the last call are this thing's.)
    size_t told = 0;
    auto drew = [&]([[maybe_unused]] int op) {
#if BLIT_DEV
        if (paint_)
            for (size_t k = told; k < draws_.size(); ++k) paint_->building().drawn(op, pipe_name(draws_[k].pipeline), {draws_[k].x, draws_[k].y, draws_[k].x + draws_[k].w, draws_[k].y + draws_[k].h});
#endif
        told = draws_.size();
    };
    auto op_of = [&]([[maybe_unused]] char which, [[maybe_unused]] u32 i) {
#if BLIT_DEV
        if (paint_) return which == 'v' ? paint_views_[i] : which == 'b' ? paint_boxes_[i] : paint_pictures_[i];
#endif
        return -1;
    };
    u32 bound = BLIT_PIPE_TEXT, pushed = 0;
    auto bind = [&](u32 pipe) { bound = pipe; };
    auto push = [&](const Uniforms& block) {
        const size_t at = uniforms_.size();
        uniforms_.resize(at + sizeof(Uniforms));
        std::memcpy(uniforms_.data() + at, &block, sizeof(Uniforms));
        pushed = static_cast<u32>(at / sizeof(Uniforms));
    };
    auto draw_in = [&](int left, int top, int right, int bottom) {
        if (right <= left || bottom <= top) return;
        draws_.push_back({bound, pushed, left, top, right - left, bottom - top, 0});
    };
    // The pictures to go over what is drawn so far: those after `popups`
    // popups (the frame's own, and the colour emoji in the text and boxes).
    const u32 pictures = std::min(fd.picture_count, kMaxPictures);
    u32 next_picture = 0;
    auto pictures_after = [&](u32 popups) {
        for (;;) {
            const PictureDraw* next = nullptr;
            if (next_picture < pictures && fd.pictures[next_picture].after <= popups) next = &fd.pictures[next_picture++];
            else break;
            const PictureDraw& pd = *next;
            const u32 image = pict_gpu(pd.image);  // (0: none, or one of a device gone, which its owner makes again)
            if (!image) continue;
            int left = static_cast<int>(std::floor(pd.rect[0])), top = static_cast<int>(std::floor(pd.rect[1]));
            int right = static_cast<int>(std::ceil(pd.rect[2])), bottom = static_cast<int>(std::ceil(pd.rect[3]));
            left = std::max({left, pd.clip[0], 0}), top = std::max({top, pd.clip[1], 0});
            right = std::min({right, pd.clip[2], static_cast<int>(w)}), bottom = std::min({bottom, pd.clip[3], static_cast<int>(h)});
            if (right <= left || bottom <= top) continue;
            PictureUniforms pu{};
            std::memcpy(pu.rect, pd.rect, sizeof pu.rect);
            pu.fx[0] = pd.radius;
            pu.fx[1] = pd.opacity;
            pu.fx[2] = pd.sharp ? 1.0f : 0.0f;
            pu.fx[3] = pd.checker;
            std::memcpy(pu.check_a, pd.check_a, sizeof pu.check_a);
            std::memcpy(pu.check_b, pd.check_b, sizeof pu.check_b);
            const size_t at = uniforms_.size();
            uniforms_.resize(at + sizeof(Uniforms));
            std::memset(uniforms_.data() + at, 0, sizeof(Uniforms));
            std::memcpy(uniforms_.data() + at, &pu, sizeof pu);
            // Written straight where nothing of it is see-through and it fills
            // its rectangle to the pixel: the GPU then leaves out what is under
            // it (the tab's box), which blending would make it draw.
            const bool whole = std::floor(pd.rect[0]) == pd.rect[0] && std::floor(pd.rect[1]) == pd.rect[1] && std::floor(pd.rect[2]) == pd.rect[2] && std::floor(pd.rect[3]) == pd.rect[3];
            const bool solid = whole && pd.opacity >= 1 && pd.radius <= 0 && (!pd.clear || pd.checker > 0);
            draws_.push_back({solid ? BLIT_PIPE_IMAGE_SOLID : BLIT_PIPE_IMAGE, static_cast<u32>(at / sizeof(Uniforms)), left, top, right - left, bottom - top, image});
            drew(op_of('p', next_picture - 1));
        }
    };
    // Each text view is the one triangle, cut to the view's rectangle: a
    // side panel, tab bars and line numbers have the rest of the window, and
    // so do the other views.
    auto draw_view = [&](u32 i) {
        const TextView& v = fd.views[i];
        const int left = std::max(v.x, 0), top = std::max(v.y, 0);
        const int right = std::min(v.x + v.w, static_cast<int>(w)), bottom = std::min(v.y + v.h, static_cast<int>(h));
        if (right <= left || bottom <= top || !v.grid.cols || !v.grid.rows) return;
        // (The shader that rounds what is selected and draws colour glyphs, and
        // the one that dims too, only where there is something for them to do.)
        bind(v.dim > 0 ? BLIT_PIPE_TEXT_DIM : v.sel_radius > 0 || view_colour_[i] ? BLIT_PIPE_TEXT_FX : BLIT_PIPE_TEXT);
        std::memcpy(u.cur_rect, v.cursor, sizeof u.cur_rect);
        u.cur_color[3] = v.cursor_block ? 0.5f : 1.0f;
        std::memcpy(u.thumb_rect, v.thumb, sizeof u.thumb_rect);
        u.thumb_color[3] = fd.theme.thumb[3] * v.thumb_alpha;
        std::memcpy(u.tint_rect, v.tint, sizeof u.tint_rect);
        u.radii[0] = v.sel_radius;
        u.radii[1] = v.cursor_radius;
        u.radii[2] = v.match_radius;
        u.radii[3] = v.tint_radius;
        u.fx[0] = v.dim;
        u.fx[1] = v.sel_radius > 0 ? 1.0f : 0.0f;
        u.origin[0] = v.origin[0] - static_cast<float>(v.x);
        u.origin[1] = v.origin[1] - static_cast<float>(v.y);
        u.cols = v.grid.cols;
        u.rows = v.grid.rows;
        u.cell_base = view_base[i];
        if (paged_atlas) metrics(u, v.font);
        push(u);
        draw_in(left, top, right, bottom);
        drew(op_of('v', i));
        if (paged_atlas) metrics(u, nullptr);
    };
    for (u32 i = 0; i < fd.view_count; ++i)
        if (!fd.views[i].after) draw_view(i);
    // (One in a box over the others, the drawer's, after the popups before it.)
    auto views_after = [&](u32 popups) {
        for (u32 i = 0; i < fd.view_count; ++i)
            if (fd.views[i].after && fd.views[i].after == popups) draw_view(i);
    };
    // Each popup is the same triangle again, cut down to the popup's box,
    // with its own cells and colours, through the popup shader.
    // A plain one is written straight, as before. One with round corners
    // or less than full opacity is laid over what is there, shadow and all,
    // and may draw outside its box. One that only casts a shadow (a tab bar
    // over the text under it) is written straight too, and just its shadow
    // is laid over what is around it, in up to four strips: blending all of
    // a box that hides what is under it anyway would be paid for per pixel.
    // (Pictures are in the order they are drawn; one is put after the popups
    // before it, under the ones after.)
    // (They come nearly in order: looked at, and put in order, keeping the
    // order of those after the same popup, only where they are not. A
    // count of each popup's, not a sort: nothing is allocated past the
    // first frame that needs it.)
    auto by_after = [](const PictureDraw& a, const PictureDraw& b) { return a.after < b.after; };
    PictureDraw *const drawn_from = std::begin(fd.pictures), *const drawn_to = drawn_from + pictures;
    if (std::any_of(drawn_from, drawn_to, [](const PictureDraw& p) { return p.after > kMaxPopups; })) [[unlikely]] {
        std::stable_sort(drawn_from, drawn_to, by_after);
    } else if (!std::is_sorted(drawn_from, drawn_to, by_after)) {
        u32 counts[kMaxPopups + 2] = {};
        auto bucket = [](u32 after) { return after; };
        for (u32 i = 0; i < pictures; ++i) ++counts[bucket(fd.pictures[i].after)];
        u32 at = 0;
        for (u32& c : counts) at += std::exchange(c, at);
        sorted_.resize(pictures);
        for (u32 i = 0; i < pictures; ++i) sorted_[counts[bucket(fd.pictures[i].after)]++] = fd.pictures[i];
        std::copy(sorted_.begin(), sorted_.end(), drawn_from);
    }
    u32 base = text_total;
    for (u32 i = 0; i < fd.popup_count; ++i) {
        pictures_after(i);
        views_after(i);
        const Popup& p = fd.popups[i];
        const u32 n = p.cols * p.rows;
        const bool has_cells = n > 0;  // (an empty popup has no cells to read)
        const bool shadowed = p.shadow > 0 && p.shadow_alpha > 0 && fd.theme.shadow > 0;
        const bool laid_over = p.radius > 0 || p.opacity < 1;
        // How far the shadow shows on each side: the wide one fades out
        // 0.35 of its reach from the box, further the way it falls and less
        // the other way; the close one is all round. (See shade() in the shader.)
        auto reach = [&](float fall) { return shadowed ? static_cast<int>(std::ceil(std::max(std::max(2.0f, p.shadow * 0.12f), p.shadow * 0.35f + fall))) + 1 : 0; };
        // The box, and the box with its shadow, as far as they are in the window (and in the clip, the shadow).
        const int ix0 = std::max(p.x, 0), iy0 = std::max(p.y, 0);
        const int ix1 = std::min(p.x + p.w, static_cast<int>(w)), iy1 = std::min(p.y + p.h, static_cast<int>(h));
        int ox0 = std::max(p.x - reach(-p.shadow_dx), 0), oy0 = std::max(p.y - reach(-p.shadow_dy), 0);
        int ox1 = std::min(p.x + p.w + reach(p.shadow_dx), static_cast<int>(w)), oy1 = std::min(p.y + p.h + reach(p.shadow_dy), static_cast<int>(h));
        if (p.clip[2] > p.clip[0] && p.clip[3] > p.clip[1]) {
            ox0 = std::max(ox0, p.clip[0]), oy0 = std::max(oy0, p.clip[1]);
            ox1 = std::min(ox1, p.clip[2]), oy1 = std::min(oy1, p.clip[3]);
        }
        if (p.opacity > 0 && has_cells && (laid_over ? ox1 > ox0 && oy1 > oy0 : ix1 > ix0 && iy1 > iy0)) {
            Uniforms pu = u;
            std::memcpy(pu.bg, p.bg ? p.bg : fd.theme.popup_bg, sizeof pu.bg);
            if (p.sel) std::memcpy(pu.sel, p.sel, sizeof pu.sel);
            if (p.tones) std::memcpy(pu.tones, p.tones, sizeof pu.tones);
            if (p.palette) std::memcpy(pu.palette, p.palette, sizeof pu.palette);
            std::memcpy(pu.cur_color, fd.theme.hover, sizeof pu.cur_color);  // (a popup has no cursor: the slot carries the colour of cells under the mouse)
            pu.radii[0] = std::min(p.radius, static_cast<float>(std::min(p.w, p.h)) * 0.5f);
            pu.radii[1] = p.pill;
            pu.shadow[0] = p.shadow;
            pu.shadow[1] = shadowed && laid_over ? fd.theme.shadow * p.shadow_alpha : 0.0f;
            pu.shadow[2] = p.shadow_dx;
            pu.shadow[3] = p.shadow_dy;
            pu.inset[0] = p.pill_dx;
            pu.inset[1] = p.pill_dy;
            pu.inset[3] = p.pill_out;
            pu.inset[2] = laid_over ? p.opacity : 1.0f;
            pu.origin[0] = -static_cast<float>(p.x + p.pad_x);
            pu.origin[1] = -static_cast<float>(p.y + p.pad_y);
            pu.cols = p.cols;
            pu.rows = p.rows;
            pu.cell_base = base;
            pu.frame_rect[0] = static_cast<float>(p.x);
            pu.frame_rect[1] = static_cast<float>(p.y);
            pu.frame_rect[2] = static_cast<float>(p.x + p.w);
            pu.frame_rect[3] = static_cast<float>(p.y + p.h);
            std::memcpy(pu.border, fd.theme.popup_border, sizeof(float) * 3);
            pu.border[3] = p.border_px;
            if (paged_atlas && p.font) metrics(pu, p.font);
            auto draw = draw_in;
            if (laid_over) {
                bind(BLIT_PIPE_POPUP_BLEND);
                push(pu);
                draw(ox0, oy0, ox1, oy1);
            } else if (p.pill > 0 && (p.pill_dy < 0 || p.rows < 2)) {
                bind(BLIT_PIPE_POPUP_FX);
                push(pu);
                draw(ix0, iy0, ix1, iy1);
            } else {
                // A tall box with rounded runs (the side panel): most of its
                // rows have nothing lit in them, and those are drawn by the
                // plain shader. Rows are taken in bands of one kind. With
                // square corners the plain one draws what is selected too,
                // and only rows under the mouse are not its own.
                const u32* box = cells + base;
                const u32 lights = p.pill > 0 ? kCellSelected | kCellHover : kCellHover;
                lit_rows_.assign(p.rows, 0);
                for (u32 r = 0; r < p.rows; ++r)
                    for (u32 c = 0; c < p.cols && !lit_rows_[r]; ++c) lit_rows_[r] = (box[static_cast<size_t>(r) * p.cols + c] & lights) != 0;
                const int ch = static_cast<int>(pu.cell[1]);
                for (u32 r = 0; r < p.rows;) {
                    u32 e = r + 1;
                    while (e < p.rows && lit_rows_[e] == lit_rows_[r]) ++e;
                    bind(lit_rows_[r] ? BLIT_PIPE_POPUP_FX : BLIT_PIPE_POPUP);
                    push(pu);
                    // (The margins above the first row and below the last go with those rows.)
                    const int top = r == 0 ? iy0 : p.y + p.pad_y + static_cast<int>(r) * ch;
                    const int bottom = e == p.rows ? iy1 : p.y + p.pad_y + static_cast<int>(e) * ch;
                    draw(ix0, std::max(top, iy0), ix1, std::min(bottom, iy1));
                    r = e;
                }
            }
            if (shadowed && !laid_over) {
                bind(BLIT_PIPE_POPUP_BLEND);
                pu.shadow[1] = fd.theme.shadow * p.shadow_alpha;
                push(pu);
                draw(ox0, oy0, ox1, std::min(iy0, oy1));                                       // above the box
                draw(ox0, std::max(iy1, oy0), ox1, oy1);                                       // below it
                draw(ox0, std::max(iy0, oy0), std::min(ix0, ox1), std::min(iy1, oy1));         // left of it
                draw(std::max(ix1, ox0), std::max(iy0, oy0), ox1, std::min(iy1, oy1));         // right of it
            }
        }
        drew(op_of('b', i));
        base += n;
    }
    pictures_after(~0u);
    views_after(fd.popup_count);
    if (const int ended = blit_gpu_end(gpu_, uniforms_.data(), sizeof(Uniforms), uniforms_.size() / sizeof(Uniforms), draws_.data(), static_cast<u32>(draws_.size()), &gt);
        ended != BLIT_FRAME_DRAWN)
        return ended == BLIT_FRAME_LOST ? kLost : kFailed;
#if BLIT_DEV
    if (paint_) paint_->finish();
#endif
    if (stats) {
        const u64 t5 = now_ns();
        stats->fill_ns = fill_ns;
        stats->layout_ns = layout_ns;
        stats->wait_ns = gt.target_ns;
        stats->cpu_ns = t5 - t0 - wait;
        stats->begin_ns = early ? gt.free_ns : t_begin - t0 - wait;  // (waiting for a frame's memory: the GPU is behind)
        stats->upload_ns = t3 - t2;             // (the atlas rows; the cells are written where the GPU reads them)
        stats->pass_ns = t5 - t3 - gt.submit_ns;
        stats->submit_ns = gt.submit_ns;
        stats->uploaded = atlas_changed;
    }
    return kDrawn;
}

void Renderer::wait_idle() {
    if (gpu_) blit_gpu_wait_idle(gpu_);
}

bool Renderer::read_pixels(std::vector<u8>& rgba, int* w, int* h) {
    if (!gpu_ || !off_w_) return false;
    rgba.resize(static_cast<size_t>(off_w_) * static_cast<size_t>(off_h_) * 4);
    if (!blit_gpu_read_pixels(gpu_, rgba.data(), off_w_, off_h_)) return false;
    *w = off_w_;
    *h = off_h_;
    return true;
}

const char* Renderer::driver() const { return gpu_ ? blit_gpu_name(gpu_) : ""; }

const char* Renderer::draw_info() const { return gpu_ ? blit_gpu_info(gpu_) : ""; }

void Renderer::setup_times(u64* library_ns, u64* pipelines_ns, bool* cached) const {
    uint64_t l = 0, p = 0;
    int c = 0;
    if (gpu_) blit_gpu_setup_times(gpu_, &l, &p, &c);
    *library_ns = l;
    *pipelines_ns = p;
    *cached = c != 0;
}

}  // namespace blit

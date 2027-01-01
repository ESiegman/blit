#include "uipaint.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_SYNTHESIS_H

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include <SDL3/SDL.h>

#include "fnv.hpp"
#include "font.hpp"
#include "luma.hpp"
#include "paintindex.hpp"
#include "raster.hpp"
#include "render.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

FT_Library ft_lib() {
    static FT_Library lib = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (FT_Init_FreeType(&lib)) lib = nullptr;
    }
    return lib;
}

bool exists(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
}

// A text's key with what else it is drawn with (size, weight, colour) in
// it: that seed hashed first, a byte at a time. (Taken as FNV's starting
// value, it collided: "b" and "f", 4 apart, with seeds 4 apart, two sizes
// or two inks, were one key, and the cache drew the other's letter.)
u64 text_key(std::string_view s, u64 seed) { return fnv1a(s, fnv1a_value(seed, kFnvStart)); }

u64 colour_key(const float rgba[4]) {
    u32 c = 0;
    for (int i = 0; i < 4; ++i) c = c << 8 | static_cast<u32>(std::clamp(rgba[i], 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

}  // namespace

struct UiPaint::Face {
    FT_Face face = nullptr;
    int px = 0;
    bool fake_bold = false;
#if BLIT_DEV
    std::string file;
#endif
    ~Face() {
        if (face) FT_Done_Face(face);
    }
    void size(int want) {
        if (want != px && face) {
            FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(want));
            px = want;
        }
    }
};

// The UI face's file: the system's own, else the desktop's sans; none, none of them.
std::string ui_face_file() {
    // (the system's own UI face first)
    static const char* const kFaces[] = {
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/HelveticaNeue.ttc",
        "/usr/share/fonts/inter/InterVariable.ttf",
        "/usr/share/fonts/truetype/inter/Inter-Regular.ttf",
        "/usr/share/fonts/TTF/Inter-Regular.ttf",
        "/usr/share/fonts/cantarell/Cantarell-VF.otf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    std::string path;
    for (const char* f : kFaces)
        if (exists(f)) {
            path = f;
            break;
        }
    if (path.empty()) path = system_sans_font();  // (the desktop's, as Arch's FreeSans or Adwaita Sans)
    return path;
}

UiPaint::UiPaint() = default;
UiPaint::~UiPaint() = default;

bool UiPaint::ok() const { return !faces_.empty(); }

std::unique_ptr<UiPaint::Face> UiPaint::load(const std::string& file, int index, int weight) {
    FT_Library lib = ft_lib();
    if (!lib) return nullptr;
    auto f = std::make_unique<Face>();
    if (FT_New_Face(lib, file.c_str(), index, &f->face) || !FT_IS_SCALABLE(f->face)) {
        if (f->face) FT_Done_Face(f->face), f->face = nullptr;
        return nullptr;
    }
    // A face that varies by weight: set to the one wanted; one that
    // does not is thickened for bold.
    FT_MM_Var* mm = nullptr;
    bool set = false;
    if (FT_HAS_MULTIPLE_MASTERS(f->face) && !FT_Get_MM_Var(f->face, &mm) && mm) {
        std::vector<FT_Fixed> coords(mm->num_axis);
        for (FT_UInt a = 0; a < mm->num_axis; ++a) {
            coords[a] = mm->axis[a].def;
            if (mm->axis[a].tag == FT_MAKE_TAG('w', 'g', 'h', 't')) {
                coords[a] = std::clamp<FT_Fixed>(static_cast<FT_Fixed>(weight) << 16, mm->axis[a].minimum, mm->axis[a].maximum);
                set = true;
            }
        }
        FT_Set_Var_Design_Coordinates(f->face, mm->num_axis, coords.data());
        FT_Done_MM_Var(lib, mm);
    }
    f->fake_bold = weight > 500 && !set;
#if BLIT_DEV
    f->file = file;
#endif
    return f;
}

void UiPaint::open(const std::string& code_font) {
    if (opened_) return;
    opened_ = true;
    FT_Library lib = ft_lib();
    if (!lib) return;
    std::string path = ui_face_file();
    if (path.empty()) path = code_font;
    if (path.empty()) return;
    // (Helvetica Neue's collection: its regular and its medium faces.)
    const bool helvetica = path.ends_with("HelveticaNeue.ttc");
    std::unique_ptr<Face> regular = load(path, 0, 400), bold = load(path, helvetica ? 10 : 0, 600);
    if (!regular) return;
    path_ = path;
    faces_.push_back(std::move(regular));
    faces_.push_back(bold ? std::move(bold) : load(path, 0, 700));
    if (!faces_.back()) faces_.pop_back();
    if (faces_.size() < 2) {
        faces_.push_back(load(path, 0, 700));
        if (!faces_.back()) return faces_.clear();
    }
    // For the keys' symbols and arrows a UI face may lack.
    for (const char* f : {"/System/Library/Fonts/Apple Symbols.ttf", "/System/Library/Fonts/Menlo.ttc"})
        if (exists(f))
            if (auto x = load(f, 0, 400)) faces_.push_back(std::move(x));
    if (!code_font.empty() && code_font != path)
        if (auto x = load(code_font, 0, 400)) mono_ = static_cast<int>(faces_.size()), faces_.push_back(std::move(x));
    for (const FontFile& ff : font_fallbacks()) {
        if (faces_.size() > 8) break;
        if (auto x = load(ff.path, ff.index, 400)) faces_.push_back(std::move(x));
    }
}

void UiPaint::begin(Renderer* gpu, FrameDesc* fd, float scale, int w, int h) {
    gpu_ = gpu;
    if (gpu && gpu->device_generation() != device_gen_) {  // (the GPU's device made again: every picture is of the one gone)
        device_gen_ = gpu->device_generation();
        cache_.clear();
    }
    fd_ = fd;
    scale_ = scale;
    w_ = w, h_ = h;
    after_ = 0;
    cut_.clear();
    unclip();
    ++frame_;
}

void UiPaint::end() {
    // Pictures not asked for in a while are let go of.
    if (frame_ % 300 != 0 || cache_.size() < 256) return;
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (it->second.used + 600 < frame_) {
            if (it->second.image && gpu_) gpu_->image_drop(it->second.image);
            it = cache_.erase(it);
        } else {
            ++it;
        }
    }
}

void UiPaint::over_popups() {
    if (fd_) after_ = fd_->popup_count;
}

void UiPaint::clip(int x0, int y0, int x1, int y1) {
    clip_[0] = x0, clip_[1] = y0, clip_[2] = x1, clip_[3] = y1;
}

void UiPaint::unclip() { clip(0, 0, std::max(w_, 1), std::max(h_, 1)); }

// (In the faces that have the characters.)
double UiPaint::shape(std::string_view s, int px, int face, std::vector<u32>* cps, std::vector<double>* xs) {
    if (faces_.empty()) return 0;
    double pen = 0;
    const u8* p = reinterpret_cast<const u8*>(s.data());
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(p + i, s.size() - i);
        i += std::max<size_t>(d.len, 1);
        const u32 cp = d.cp < 0x20 ? ' ' : d.cp;
        Face* f = faces_[static_cast<size_t>(face)].get();
        FT_UInt gi = FT_Get_Char_Index(f->face, cp);
        for (size_t k = 2; !gi && k < faces_.size(); ++k)
            if ((gi = FT_Get_Char_Index(faces_[k]->face, cp))) f = faces_[k].get();
        if (!gi && lacked_.insert(cp).second)  // (looked for once among all the system's fonts, as the text's are)
            for (const FontFile& ff : font_fallbacks_for(cp)) {
                std::unique_ptr<Face> more = load(ff.path, ff.index, 400);
                if (!more || !(gi = FT_Get_Char_Index(more->face, cp))) continue;
                faces_.push_back(std::move(more));
                f = faces_.back().get();
                break;
            }
        if (!gi) f = faces_[static_cast<size_t>(face)].get();
        f->size(px);
        if (cps) cps->push_back(cp);
        if (xs) xs->push_back(pen);
        if (!FT_Load_Glyph(f->face, gi, FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP))
            pen += static_cast<double>(f->face->glyph->linearHoriAdvance) / 65536.0 + (f->fake_bold ? px / 24.0 : 0.0);
    }
    if (xs) xs->push_back(pen);
    return pen;
}

int UiPaint::text_w(std::string_view s, float pt, bool bold) { return width_in(bold ? 1 : 0, s, pt); }
int UiPaint::code_w(std::string_view s, float pt) { return width_in(mono_, s, pt); }

int UiPaint::width_in(int face, std::string_view s, float pt) {
    if (faces_.empty()) return 0;
    const int px = std::max(1, static_cast<int>(std::lround(pt * scale_)));
    const u64 key = text_key(s, static_cast<u64>(px) * 16 + static_cast<u64>(face));
    if (const auto it = widths_.find(key); it != widths_.end()) return it->second;
    const int w = static_cast<int>(std::ceil(shape(s, px, face, nullptr, nullptr)));
    if (widths_.size() > 8192) widths_.clear();
    widths_[key] = w;
    return w;
}

size_t UiPaint::fit(int face, std::string_view s, float pt, int most) {
    if (faces_.empty()) return s.size();
    const int px = std::max(1, static_cast<int>(std::lround(pt * scale_)));
    const u64 key = text_key(s, (static_cast<u64>(px) * 16 + static_cast<u64>(face)) * 1000003ull + static_cast<u64>(most));
    if (const auto it = fits_.find(key); it != fits_.end()) return it->second;
    std::vector<double> xs;
    shape(s, px, face, nullptr, &xs);
    const double dots = shape("\xE2\x80\xA6", px, face, nullptr, nullptr);
    // From the end: whole characters, no space before the ellipsis.
    size_t end = s.size(), n = xs.size() - 1;
    while (end > 0) {
        do {
            --end;
            while (end > 0 && is_cont(static_cast<u8>(s[end]))) --end;
            if (n > 0) --n;
        } while (end > 0 && s[end - 1] == ' ');
        if (static_cast<int>(std::ceil(xs[n] + dots)) <= most) break;
    }
    if (fits_.size() > 8192) fits_.clear();
    fits_[key] = end;
    return end;
}

const UiPaint::Entry* UiPaint::text_entry(std::string_view s, float pt, int face, const float rgba[4]) {
    if (faces_.empty() || !gpu_ || s.empty()) return nullptr;
    const int px = std::max(1, static_cast<int>(std::lround(pt * scale_)));
    const u64 key = text_key(s, (colour_key(rgba) * 1000003ull + static_cast<u64>(px)) * 32 + static_cast<u64>(face) + 1);
    if (auto it = cache_.find(key); it != cache_.end() && it->second.image) {  // (none: the GPU did not take it, so it is tried again)
        it->second.used = frame_;
        return &it->second;
    }
    std::vector<u32> cps;
    std::vector<double> xs;
    const int width = static_cast<int>(std::ceil(shape(s, px, face, &cps, &xs)));
    Face* f0 = faces_[static_cast<size_t>(face)].get();
    f0->size(px);
    const int asc = static_cast<int>(std::ceil(f0->face->size->metrics.ascender / 64.0));
    const int desc = static_cast<int>(std::ceil(-f0->face->size->metrics.descender / 64.0));
    const int W = width + 4, H = asc + desc + 2;
    std::vector<float> cov(static_cast<size_t>(W) * H, 0.0f);
    for (size_t g = 0; g < cps.size(); ++g) {
        const u32 cp = cps[g];
        Face* f = f0;
        FT_UInt gi = FT_Get_Char_Index(f->face, cp);
        for (size_t k = 2; !gi && k < faces_.size(); ++k)
            if ((gi = FT_Get_Char_Index(faces_[k]->face, cp))) f = faces_[k].get();
        if (!gi) continue;
        f->size(px);
        if (FT_Load_Glyph(f->face, gi, FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP)) continue;
        FT_GlyphSlot slot = f->face->glyph;
        if (f->fake_bold) FT_GlyphSlot_Embolden(slot);
        if (FT_Render_Glyph(slot, FT_RENDER_MODE_LIGHT)) continue;
        const FT_Bitmap& bm = slot->bitmap;
        const int ox = 1 + static_cast<int>(std::lround(xs[g])) + slot->bitmap_left, oy = 1 + asc - slot->bitmap_top;
        for (unsigned r = 0; r < bm.rows; ++r) {
            const int y = oy + static_cast<int>(r);
            if (y < 0 || y >= H) continue;
            const unsigned char* row = bm.buffer + static_cast<ptrdiff_t>(r) * bm.pitch;
            for (unsigned c = 0; c < bm.width; ++c) {
                const int x = ox + static_cast<int>(c);
                if (x < 0 || x >= W) continue;
                float& v = cov[static_cast<size_t>(y) * W + x];
                v = std::min(1.0f, v + row[c] / 255.0f);
            }
        }
    }
    // Light text on a dark ground is made a little heavier, as the system draws it.
    const float gamma = is_dark(rgba) ? 0.92f : 0.78f;
    std::vector<u8> px4(static_cast<size_t>(W) * H * 4);
    for (size_t i = 0; i < cov.size(); ++i) {
        const float a = std::pow(cov[i], gamma) * rgba[3];
        px4[i * 4 + 0] = static_cast<u8>(std::lround(rgba[0] * a * 255));
        px4[i * 4 + 1] = static_cast<u8>(std::lround(rgba[1] * a * 255));
        px4[i * 4 + 2] = static_cast<u8>(std::lround(rgba[2] * a * 255));
        px4[i * 4 + 3] = static_cast<u8>(std::lround(a * 255));
    }
    Entry e;
    e.image = gpu_->image_add(px4.data(), W, H, false);
    e.w = W, e.h = H, e.base = 1 + asc;
    e.used = frame_;
    return &(cache_[key] = e);
}

bool UiPaint::put(const Entry& e, float x, float y, float w, float h, float radius, float opacity, bool clear, PaintSite by) {
    if (!fd_ || !e.image || fd_->picture_count >= kMaxPictures) return false;
    PictureDraw& pd = paint_slot(fd_->pictures, fd_->picture_count++, by);
    pd = {};
    pd.image = e.image;
    pd.rect[0] = x, pd.rect[1] = y, pd.rect[2] = x + w, pd.rect[3] = y + h;
    std::memcpy(pd.clip, clip_, sizeof pd.clip);
    pd.after = after_;
    pd.radius = radius;
    pd.opacity = opacity;
    pd.clear = clear;
    return true;
}

// What the picture just put is, for the inspector of blit's own interface.
void UiPaint::told([[maybe_unused]] PaintKind kind, [[maybe_unused]] const float rgba[4], [[maybe_unused]] std::string_view text, [[maybe_unused]] int face, [[maybe_unused]] int px) {
#if BLIT_DEV
    if (!fd_ || !fd_->noting || !fd_->picture_count) return;
    PaintLabel l;
    l.kind = kind;
    std::memcpy(l.ink, rgba, sizeof l.ink);
    if (kind == PaintKind::kLabel) {
        l.text = text;
        l.font = faces_[static_cast<size_t>(face)]->file;
        l.font_px = static_cast<float>(px);
        l.bold = face == 1;
        l.code = face == mono_ && mono_ != 0;
    }
    fd_->noting->label(fd_->picture_count - 1, std::move(l));
#endif
}

int UiPaint::text(int x, int y, int h, std::string_view s, float pt, const float rgba[4], bool bold, int most, PaintSite by) { return text_in(bold ? 1 : 0, x, y, h, s, pt, rgba, most, by); }
int UiPaint::code(int x, int y, int h, std::string_view s, float pt, const float rgba[4], int most, PaintSite by) { return text_in(mono_, x, y, h, s, pt, rgba, most, by); }

int UiPaint::text_in(int face, int x, int y, int h, std::string_view s, float pt, const float rgba[4], int most, PaintSite by) {
    if (s.empty() || most <= 0 || faces_.empty()) return 0;
    std::string cut;
    if (most != INT_MAX && width_in(face, s, pt) > most) {
        // Cut by whole characters, with an ellipsis.
        if (cut_.size() < 256) cut_.emplace_back(s);
        cut.assign(s.substr(0, fit(face, s, pt, most)));
        cut += "\xE2\x80\xA6";
        s = cut;
    }
    const Entry* e = text_entry(s, pt, face, rgba);
    if (!e) return 0;
    // The line's ink centred down the box: its caps' middle on the box's.
    const int px = std::max(1, static_cast<int>(std::lround(pt * scale_)));
    const int cap = static_cast<int>(std::lround(px * 0.70f));
    const int base = y + (h + cap) / 2;
    if (put(*e, static_cast<float>(x - 1), static_cast<float>(base - e->base), static_cast<float>(e->w), static_cast<float>(e->h), 0, 1, true, by))
        told(PaintKind::kLabel, rgba, s, face, px);
    return e->w - 4;
}

int UiPaint::text_mid(int cx, int y, int h, std::string_view s, float pt, const float rgba[4], bool bold, PaintSite by) {
    const int w = text_w(s, pt, bold);
    return text(cx - w / 2, y, h, s, pt, rgba, bold, INT_MAX, by);
}

int UiPaint::text_end(int x1, int y, int h, std::string_view s, float pt, const float rgba[4], bool bold, PaintSite by) {
    const int w = text_w(s, pt, bold);
    return text(x1 - w, y, h, s, pt, rgba, bold, INT_MAX, by);
}

void UiPaint::rect(int x, int y, int w, int h, const float rgba[4], float radius, float opacity, PaintSite by) {
    if (w <= 0 || h <= 0 || !gpu_ || rgba[3] <= 0) return;
    // (blit's corners are restrained: 3 points at most, a lamp's round dot
    // the one exception. No pills, no soft slabs.)
    if (!(w == h && radius * 2 >= static_cast<float>(w) - 1)) radius = std::min(radius, 3 * scale_);
    const u64 key = colour_key(rgba) * 31 + 0xB0C5;
    auto it = cache_.find(key);
    if (it == cache_.end() || !it->second.image) {
        const float a = rgba[3];
        const u8 px[4] = {static_cast<u8>(std::lround(rgba[0] * a * 255)), static_cast<u8>(std::lround(rgba[1] * a * 255)),
                          static_cast<u8>(std::lround(rgba[2] * a * 255)), static_cast<u8>(std::lround(a * 255))};
        Entry e;
        e.image = gpu_->image_add(px, 1, 1, false);
        e.w = e.h = 1;
        it = cache_.insert_or_assign(key, e).first;
    }
    it->second.used = frame_;
    if (put(it->second, static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), radius, opacity, rgba[3] < 1 || opacity < 1, by))
        told(PaintKind::kFill, rgba);
}

void UiPaint::frame(int x, int y, int w, int h, const float line_rgba[4], const float fill_rgba[4], float radius, int line, PaintSite by) {
    rect(x, y, w, h, line_rgba, radius, 1, by);
    rect(x + line, y + line, w - 2 * line, h - 2 * line, fill_rgba, std::max(0.0f, radius - static_cast<float>(line)), 1, by);
}

// ---------------------------------------------------------------- icons

namespace {

// An icon's drawing on its 16-unit grid: lines stroked, and shapes filled.
struct IconDraw {
    RasterPath lines, solid;
    float width = 1.4f;
    void line(float x0, float y0, float x1, float y1) {
        lines.move_to(x0, y0);
        lines.line_to(x1, y1);
    }
    void poly(std::initializer_list<float> xy, bool closed, bool fill = false) {
        RasterPath& p = fill ? solid : lines;
        const float* v = xy.begin();
        for (size_t i = 0; i + 1 < xy.size(); i += 2) i == 0 ? p.move_to(v[i], v[i + 1]) : p.line_to(v[i], v[i + 1]);
        if (closed) p.close();
    }
    void circle(float cx, float cy, float r, bool fill = false) { (fill ? solid : lines).ellipse(cx, cy, r, r); }
    void box(float x, float y, float w, float h, float r, bool fill = false) { (fill ? solid : lines).rect(x, y, w, h, r); }
};

void draw_icon(UiIcon which, IconDraw& d) {
    switch (which) {
        case UiIcon::kFolder: d.poly({1.5f, 3.5f, 6, 3.5f, 7.5f, 5, 14.5f, 5, 14.5f, 12.5f, 1.5f, 12.5f}, true); break;
        case UiIcon::kFolderOpen:
            d.poly({1.5f, 12.5f, 1.5f, 3.5f, 6, 3.5f, 7.5f, 5, 12.5f, 5, 12.5f, 7}, false);
            d.poly({1.5f, 12.5f, 3.8f, 7, 15, 7, 12.6f, 12.5f}, true);
            break;
        case UiIcon::kFile:
            d.poly({3.5f, 1.5f, 9.5f, 1.5f, 12.5f, 4.5f, 12.5f, 14.5f, 3.5f, 14.5f}, true);
            d.poly({9.5f, 1.5f, 9.5f, 4.5f, 12.5f, 4.5f}, false);
            break;
        case UiIcon::kBranch:
            d.circle(4.5f, 3.5f, 1.6f);
            d.circle(4.5f, 12.5f, 1.6f);
            d.circle(11.5f, 4.5f, 1.6f);
            d.line(4.5f, 5.1f, 4.5f, 10.9f);
            d.lines.move_to(11.5f, 6.1f);
            d.lines.cubic_to(11.5f, 9.5f, 4.5f, 8, 4.5f, 10.9f);
            break;
        case UiIcon::kWarning:
            d.poly({8, 2, 14.5f, 13.5f, 1.5f, 13.5f}, true);
            d.line(8, 6.5f, 8, 9.3f);
            d.circle(8, 11.5f, 0.85f, true);
            break;
        case UiIcon::kError:
            d.circle(8, 8, 6.3f);
            d.line(5.6f, 5.6f, 10.4f, 10.4f);
            d.line(10.4f, 5.6f, 5.6f, 10.4f);
            break;
        case UiIcon::kHammer:
            d.width = 1.6f;
            d.line(2.6f, 13.4f, 8.6f, 7.4f);
            d.poly({6.2f, 4.6f, 9.6f, 1.2f, 14.6f, 6.2f, 13.1f, 7.7f, 11.4f, 6.1f, 9.9f, 7.6f}, true, true);
            break;
        case UiIcon::kPlay: d.poly({4.5f, 2.6f, 13.2f, 8, 4.5f, 13.4f}, true, true); break;
        case UiIcon::kBug:
            d.solid.ellipse(8, 9.6f, 3.6f, 4.4f);
            d.lines.ellipse(8, 4.4f, 2.2f, 1.7f);
            d.line(4.4f, 8, 1.6f, 6.8f);
            d.line(4.4f, 11, 1.6f, 12.2f);
            d.line(11.6f, 8, 14.4f, 6.8f);
            d.line(11.6f, 11, 14.4f, 12.2f);
            d.line(6.6f, 3.2f, 5.4f, 1.6f);
            d.line(9.4f, 3.2f, 10.6f, 1.6f);
            break;
        case UiIcon::kBolt: d.poly({9.2f, 1.2f, 3.2f, 9.2f, 7.4f, 9.2f, 6.6f, 14.8f, 12.8f, 6.6f, 8.6f, 6.6f}, true, true); break;
        case UiIcon::kStop: d.box(3.5f, 3.5f, 9, 9, 1.6f, true); break;
        case UiIcon::kTerminal:
            d.box(1.5f, 2.5f, 13, 11, 2);
            d.poly({4.5f, 6, 6.5f, 8, 4.5f, 10}, false);
            d.line(8, 10.2f, 11.5f, 10.2f);
            break;
        case UiIcon::kPlug:
            d.box(4.5f, 1.5f, 7, 4.5f, 0.8f);
            d.box(3, 6, 10, 5.5f, 2);
            d.line(8, 11.5f, 8, 14.6f);
            d.line(6.5f, 3.6f, 6.5f, 3.6f);
            d.line(9.5f, 3.6f, 9.5f, 3.6f);
            break;
        case UiIcon::kFlask:
            d.poly({6.3f, 1.6f, 6.3f, 6, 2.4f, 13.4f, 13.6f, 13.4f, 9.7f, 6, 9.7f, 1.6f}, false);
            d.line(5, 1.6f, 11, 1.6f);
            d.line(4.4f, 10, 11.6f, 10);
            break;
        case UiIcon::kChart:
            d.box(2, 8.5f, 3, 5.5f, 0.8f, true);
            d.box(6.5f, 4.5f, 3, 9.5f, 0.8f, true);
            d.box(11, 1.8f, 3, 12.2f, 0.8f, true);
            break;
        case UiIcon::kSearch:
            d.circle(6.8f, 6.8f, 4.6f);
            d.line(10.2f, 10.2f, 14, 14);
            break;
        case UiIcon::kGear:
            d.circle(8, 8, 2.1f);
            d.circle(8, 8, 5);
            for (int k = 0; k < 8; ++k) {
                double s = 0, c = 0;
                raster_sincos(k * 0.785398163, &s, &c);
                d.line(8 + 5 * static_cast<float>(c), 8 + 5 * static_cast<float>(s), 8 + 6.9f * static_cast<float>(c), 8 + 6.9f * static_cast<float>(s));
            }
            break;
        case UiIcon::kChevronDown: d.poly({4, 6, 8, 10, 12, 6}, false); break;
        case UiIcon::kChevronUp: d.poly({4, 10, 8, 6, 12, 10}, false); break;
        case UiIcon::kChevronRight: d.poly({6, 4, 10, 8, 6, 12}, false); break;
        case UiIcon::kList:
            for (float y : {3.5f, 8.0f, 12.5f}) {
                d.circle(2.6f, y, 1, true);
                d.line(5.6f, y, 14, y);
            }
            break;
        case UiIcon::kBell:
            d.lines.move_to(3.5f, 12);
            d.lines.line_to(3.5f, 7.2f);
            d.lines.cubic_to(3.5f, 4.4f, 5.6f, 2.6f, 8, 2.6f);
            d.lines.cubic_to(10.4f, 2.6f, 12.5f, 4.4f, 12.5f, 7.2f);
            d.lines.line_to(12.5f, 12);
            d.line(2, 12, 14, 12);
            d.line(6.6f, 14.4f, 9.4f, 14.4f);
            break;
        case UiIcon::kClose:
            d.line(4, 4, 12, 12);
            d.line(12, 4, 4, 12);
            break;
        case UiIcon::kPlus:
            d.line(8, 3, 8, 13);
            d.line(3, 8, 13, 8);
            break;
        case UiIcon::kMinus: d.line(3, 8, 13, 8); break;
        case UiIcon::kMore:
            for (float x : {3.0f, 8.0f, 13.0f}) d.circle(x, 8, 1.3f, true);
            break;
        case UiIcon::kRefresh:
            d.lines.arc(8, 8, 5.2f, 5.2f, -1.2f, 4.2f);
            d.poly({12.9f, 1.8f, 12.9f, 5.2f, 9.5f, 5.2f}, false);
            break;
        case UiIcon::kChip:
            d.box(4, 4, 8, 8, 1.2f);
            d.box(6.3f, 6.3f, 3.4f, 3.4f, 0.4f, true);
            for (float v : {6.0f, 8.0f, 10.0f}) {
                d.line(v, 1.5f, v, 4);
                d.line(v, 12, v, 14.5f);
                d.line(1.5f, v, 4, v);
                d.line(12, v, 14.5f, v);
            }
            break;
        case UiIcon::kCube:
            d.poly({8, 1.5f, 14, 4.8f, 14, 11.2f, 8, 14.5f, 2, 11.2f, 2, 4.8f}, true);
            d.poly({2, 4.8f, 8, 8.2f, 14, 4.8f}, false);
            d.line(8, 8.2f, 8, 14.5f);
            break;
        case UiIcon::kGpu:
            d.box(1.5f, 3.5f, 13, 8.5f, 1.4f);
            d.circle(6, 7.75f, 2.3f);
            d.box(10, 5.6f, 2.6f, 1.4f, 0.3f, true);
            d.box(10, 8.6f, 2.6f, 1.4f, 0.3f, true);
            d.line(3.5f, 12, 3.5f, 14.4f);
            d.line(6.5f, 12, 6.5f, 14.4f);
            break;
        case UiIcon::kMonitor:
            d.box(1.5f, 2.5f, 13, 8.8f, 1.6f);
            d.line(5.5f, 14, 10.5f, 14);
            d.line(8, 11.3f, 8, 14);
            break;
        case UiIcon::kCheck: d.poly({3, 8.4f, 6.4f, 11.8f, 13, 4.6f}, false); break;
        case UiIcon::kSidebar:
            d.box(1.5f, 2.5f, 13, 11, 2);
            d.line(6, 2.5f, 6, 13.5f);
            break;
        case UiIcon::kPanelBottom:
            d.box(1.5f, 2.5f, 13, 11, 2);
            d.line(1.5f, 9.5f, 14.5f, 9.5f);
            break;
        case UiIcon::kCollapse:
            d.poly({4.5f, 2.5f, 8, 5.8f, 11.5f, 2.5f}, false);
            d.poly({4.5f, 13.5f, 8, 10.2f, 11.5f, 13.5f}, false);
            d.line(2, 8, 14, 8);
            break;
        case UiIcon::kDownload:
            d.line(8, 1.8f, 8, 10);
            d.poly({4.6f, 6.8f, 8, 10.2f, 11.4f, 6.8f}, false);
            d.poly({2.2f, 10.5f, 2.2f, 13.8f, 13.8f, 13.8f, 13.8f, 10.5f}, false);
            break;
        case UiIcon::kServer:
            d.box(2, 2, 12, 5, 1.4f);
            d.box(2, 9, 12, 5, 1.4f);
            d.circle(4.8f, 4.5f, 0.8f, true);
            d.circle(4.8f, 11.5f, 0.8f, true);
            break;
        case UiIcon::kDot: d.circle(8, 8, 3.2f, true); break;
        case UiIcon::kLogo:
            d.box(0.5f, 0.5f, 15, 15, 3.6f, true);
            break;
        case UiIcon::kBook:
            d.poly({8, 3.6f, 8, 14}, false);
            d.poly({8, 3.6f, 5.5f, 2.3f, 1.6f, 2.3f, 1.6f, 12.6f, 5.5f, 12.6f, 8, 14, 10.5f, 12.6f, 14.4f, 12.6f, 14.4f, 2.3f, 10.5f, 2.3f}, true);
            break;
        case UiIcon::kWave:
            d.poly({1, 11.5f, 3.5f, 11.5f, 3.5f, 4.5f, 7, 4.5f, 7, 11.5f, 10.5f, 11.5f, 10.5f, 4.5f, 13, 4.5f, 13, 11.5f, 15, 11.5f}, false);
            break;
        case UiIcon::kHistory:
            d.lines.arc(8, 8, 5.8f, 5.8f, 3.3f, 3.3f + 5.6f);
            d.poly({8, 4.6f, 8, 8, 10.4f, 9.6f}, false);
            d.poly({1.6f, 4.4f, 2.4f, 7.3f, 5.1f, 6.3f}, false);
            break;
        case UiIcon::kPanelRight:
            d.box(1.5f, 2.5f, 13, 11, 2);
            d.line(10, 2.5f, 10, 13.5f);
            break;
        case UiIcon::kInspect:
            d.circle(8, 8, 5.2f);
            d.circle(8, 8, 1.6f, true);
            d.line(8, 0.8f, 8, 3.6f);
            d.line(8, 12.4f, 8, 15.2f);
            d.line(0.8f, 8, 3.6f, 8);
            d.line(12.4f, 8, 15.2f, 8);
            break;
        case UiIcon::kKeyboard:
            d.box(1, 4, 14, 9, 1.8f);
            for (float x : {4.0f, 6.7f, 9.3f, 12.0f}) d.circle(x, 7, 0.75f, true);
            d.line(5, 10.3f, 11, 10.3f);
            break;
        case UiIcon::kMenu:  // (three bars: every command)
            for (float y : {3.5f, 8.0f, 12.5f}) d.line(2, y, 14, y);
            break;
        case UiIcon::kLink:  // (a chain's two ends)
            d.lines.arc(5, 8, 3.4f, 3.4f, 1.5708f, 4.7124f);
            d.line(5, 4.6f, 6.8f, 4.6f);
            d.line(5, 11.4f, 6.8f, 11.4f);
            d.lines.move_to(11, 4.6f);
            d.lines.arc(11, 8, 3.4f, 3.4f, -1.5708f, 1.5708f);
            d.line(9.2f, 4.6f, 11, 4.6f);
            d.line(9.2f, 11.4f, 11, 11.4f);
            d.line(5.4f, 8, 10.6f, 8);
            break;
        case UiIcon::kTag:  // (a price tag)
            d.poly({2, 2, 8, 2, 14.2f, 8.2f, 8.2f, 14.2f, 2, 8}, true);
            d.circle(5.3f, 5.3f, 1, true);
            break;
        case UiIcon::kBookmark:  // (a ribbon)
            d.poly({4, 2, 12, 2, 12, 14, 8, 10.4f, 4, 14}, true);
            break;
        case UiIcon::kCount: break;
    }
}

}  // namespace

void UiPaint::icon(UiIcon which, int x, int y, int size, const float rgba[4], PaintSite by) {
    if (!gpu_ || size <= 0) return;
    const u64 key = ((colour_key(rgba) * 131 + static_cast<u64>(which)) * 4099 + static_cast<u64>(size)) * 7 + 3;
    auto it = cache_.find(key);
    if (it == cache_.end() || !it->second.image) {
        IconDraw d;
        draw_icon(which, d);
        const float k = static_cast<float>(size) / 16.0f;
        RasterImage img(size, size);
        if (!d.solid.empty()) img.fill(raster_flatten(d.solid, k, 0, 0), rgba);
        if (!d.lines.empty()) {
            RasterStroke st;
            st.width = d.width * k;
            st.cap = RasterStroke::kRound;
            st.join = RasterStroke::kRoundJoin;
            img.fill(raster_stroke(raster_flatten(d.lines, k, 0, 0), st), rgba);
        }
        Entry e;
        e.image = gpu_->image_add(img.pixels().data(), size, size, false);
        e.w = e.h = size;
        it = cache_.insert_or_assign(key, e).first;
    }
    it->second.used = frame_;
    if (put(it->second, static_cast<float>(x), static_cast<float>(y), static_cast<float>(size), static_cast<float>(size), 0, 1, true, by))
        told(PaintKind::kIcon, rgba);
}

}  // namespace blit

#include "colourvalue.hpp"
#include "diagram.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "entities.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

// ---------------------------------------------------------------- colours

DiagramColour DiagramPalette::of(u8 which, float alpha) const {
    const float* c = ink[which < kMdInkCount ? which : 0];
    return {c[0], c[1], c[2], alpha};
}

DiagramColour DiagramPalette::tone(u8 which, float k) const {
    const float* c = ink[which < kMdInkCount ? which : 0];
    return {bg[0] + (c[0] - bg[0]) * k, bg[1] + (c[1] - bg[1]) * k, bg[2] + (c[2] - bg[2]) * k, 1};
}

DiagramColour diagram_ink_on(DiagramColour fill) {
    constexpr DiagramColour kDark{0.1f, 0.1f, 0.12f, 1}, kLight{0.96f, 0.96f, 0.97f, 1};
    const auto light_of = [](DiagramColour c) {  // (relative luminance; sRGB by a cubic, as pow differs between systems)
        const auto linear = [](float v) { return v * (v * (v * 0.305306011f + 0.682171111f) + 0.012522878f); };
        return linear(c.r) * 0.2126f + linear(c.g) * 0.7152f + linear(c.b) * 0.0722f + 0.05f;
    };
    const float l = light_of(fill);
    return l / light_of(kDark) >= light_of(kLight) / l ? kDark : kLight;
}

DiagramColour diagram_ink_on(DiagramColour fill, const DiagramPalette& p) { return fill.none() || fill.a < 0.5f ? p.of(kMdText) : diagram_ink_on(fill); }

DiagramTones::DiagramTones(const DiagramPalette& p) {
    const bool dark = p.dark();
    bg = {p.bg[0], p.bg[1], p.bg[2], 1};
    text = p.of(kMdText);
    quiet = p.tone(kMdText, dark ? 0.68f : 0.72f);
    fill = p.tone(kMdBorder, dark ? 0.17f : 0.11f);
    head = p.tone(kMdBorder, dark ? 0.3f : 0.22f);
    stroke = p.tone(kMdBorder, dark ? 0.8f : 0.75f);
    rule = p.tone(kMdBorder, dark ? 0.45f : 0.4f);
    edge = p.tone(kMdText, dark ? 0.55f : 0.6f);
    label_fill = p.tone(kMdText, dark ? 0.12f : 0.08f);
    cluster_fill = p.tone(kMdAccent, dark ? 0.06f : 0.045f);
    cluster_stroke = p.tone(kMdAccent, dark ? 0.4f : 0.45f);
    note_fill = p.tone(kMdSlice1, dark ? 0.2f : 0.16f);
    note_stroke = p.tone(kMdSlice1, 0.7f);
}

DiagramColour diagram_heat(double k, bool dark) {
    static constexpr u32 kSteps[] = {0xcce3fd, 0x9dc8f7, 0x6aabf1, 0x338ced, 0x2370cd, 0x1757ac, 0x0e3d7e};
    const double at = std::clamp(k, 0.0, 1.0) * 6;
    const size_t i = std::min<size_t>(5, static_cast<size_t>(at));
    const u32 a = kSteps[dark ? 6 - i : i], b = kSteps[dark ? 5 - i : i + 1];
    const auto part = [&](int shift) {
        const double x = a >> shift & 255, y = b >> shift & 255;
        return static_cast<float>((x + (y - x) * (at - static_cast<double>(i))) / 255);
    };
    return {part(16), part(8), part(0), 1};
}

std::vector<u8> diagram_series(const DiagramPalette& p, u8 avoid) {
    std::vector<u8> out;
    auto near_to = [&](const float* c, u8 o) {
        const float* q = p.ink[o];
        return std::fabs(c[0] - q[0]) + std::fabs(c[1] - q[1]) + std::fabs(c[2] - q[2]) < 0.24f;
    };
    for (const u8 i : {kMdSlice0, kMdSlice1, kMdSlice2, kMdSlice3, kMdHeading1, kMdHeading2, kMdHeading3, kMdAccent, kMdLink, kMdLabel, kMdCodeConstant, kMdCodeKeyword, kMdCodeType,
                       kMdCodeString}) {
        const float* c = p.ink[i];
        // (a colour, not a grey, and not too near the background in
        // brightness; and not near one already taken)
        if (std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}) < 0.12f) continue;
        if (std::fabs(luma(c) - luma(p.bg)) < 0.15f) continue;
        bool near = avoid < kMdInkCount && near_to(c, avoid);
        for (const u8 o : out) near = near || near_to(c, o);
        if (!near) out.push_back(i);
        if (out.size() == 8) break;
    }
    if (out.empty()) out.push_back(kMdAccent);
    return out;
}

bool diagram_colour(std::string_view s, DiagramColour* out) {
    s = diagram_trim(s);
    const std::string l = str_lower(s);
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    if (l.starts_with('#')) {
        const std::string h = l.substr(1);
        for (const char c : h)
            if (hex(c) < 0) return false;
        if (h.size() == 3 || h.size() == 4) {
            out->r = hex(h[0]) * 17 / 255.0f, out->g = hex(h[1]) * 17 / 255.0f, out->b = hex(h[2]) * 17 / 255.0f;
            out->a = h.size() == 4 ? hex(h[3]) * 17 / 255.0f : 1;
            return true;
        }
        if (h.size() == 6 || h.size() == 8) {
            auto byte = [&](size_t i) { return (hex(h[i]) * 16 + hex(h[i + 1])) / 255.0f; };
            out->r = byte(0), out->g = byte(2), out->b = byte(4), out->a = h.size() == 8 ? byte(6) : 1;
            return true;
        }
        return false;
    }
    if (l.starts_with("rgb")) {
        const size_t open = l.find('(');
        if (open == std::string::npos) return false;
        float v[4] = {0, 0, 0, 1};
        int n = 0;
        const char* p = l.c_str() + open + 1;
        while (n < 4 && *p) {
            char* end = nullptr;
            const float x = std::strtof(p, &end);
            if (end == p) {
                ++p;
                continue;
            }
            v[n] = *end == '%' ? x / 100 * (n < 3 ? 255 : 1) : x;
            ++n;
            p = end;
        }
        if (n < 3) return false;
        out->r = std::clamp(v[0] / 255, 0.0f, 1.0f), out->g = std::clamp(v[1] / 255, 0.0f, 1.0f), out->b = std::clamp(v[2] / 255, 0.0f, 1.0f);
        out->a = std::clamp(v[3], 0.0f, 1.0f);
        return true;
    }
    if (const std::optional<u32> n = css_colour(l)) {
        out->r = static_cast<float>(*n >> 16) / 255.0f, out->g = static_cast<float>((*n >> 8) & 255) / 255.0f, out->b = static_cast<float>(*n & 255) / 255.0f, out->a = 1;
        return true;
    }
    if (l == "transparent" || l == "none") {
        *out = {};
        out->a = 0.0001f;  // (said, and nothing: not the same as not said)
        return true;
    }
    return false;
}

void DiagramCss::over(const DiagramCss& o) {
    if (o.head_from != 255) head_from = o.head_from;
    if (o.head_to != 255) head_to = o.head_to;
    if (!o.word_from.empty()) word_from = o.word_from;
    if (!o.word_to.empty()) word_to = o.word_to;
    if (!o.fill.none()) fill = o.fill;
    if (!o.stroke.none()) stroke = o.stroke;
    if (!o.text.none()) text = o.text;
    if (o.width >= 0) width = o.width;
    if (!o.dash.empty()) dash = o.dash;
    if (o.opacity < 1) opacity = o.opacity;
    bold = bold || o.bold;
}

namespace {

u8 head_named(std::string_view name) {
    static const struct {
        const char* name;
        u8 head;
    } kNames[] = {{"none", kHeadNone}, {"arrow", kHeadArrow}, {"open", kHeadOpen}, {"circle", kHeadCircle}, {"ring", kHeadRing}, {"cross", kHeadCross}, {"triangle", kHeadTriangle},
                  {"diamond", kHeadDiamond}, {"hollow-diamond", kHeadHollowDiamond}, {"box", kHeadBox}, {"hollow-box", kHeadHollowBox}, {"one", kHeadOne},
                  {"zero-or-one", kHeadZeroOrOne}, {"one-or-more", kHeadOneOrMore}, {"zero-or-more", kHeadZeroOrMore}};
    for (const auto& n : kNames)
        if (name == n.name) return n.head;
    return 255;
}

}  // namespace

DiagramCss diagram_css(std::string_view css) {
    DiagramCss st;
    std::vector<std::string> parts;
    std::string cur;
    int depth = 0;
    bool quoted = false;
    for (const char c : css) {
        if (c == '"') quoted = !quoted;
        if (c == '(' && !quoted) ++depth;
        if (c == ')' && !quoted) --depth;
        if ((c == ',' || c == ';') && depth <= 0 && !quoted) {
            parts.push_back(cur), cur.clear();
            continue;
        }
        cur += c;
    }
    parts.push_back(cur);
    std::string last;
    for (const std::string& part : parts) {
        const size_t colon = part.find(':');
        if (colon == std::string::npos) {
            if (last == "stroke-dasharray") {  // (5,5: the comma split it)
                const float v = std::strtof(std::string(diagram_trim(part)).c_str(), nullptr);
                if (v >= 0 && v < 1000) st.dash.push_back(v);
            }
            continue;
        }
        const std::string key = str_lower(diagram_trim(std::string_view(part).substr(0, colon)));
        std::string_view value = diagram_trim(std::string_view(part).substr(colon + 1));
        if (value.ends_with("!important")) value = diagram_trim(value.substr(0, value.size() - 10));
        last = key;
        if (key == "fill" || key == "background" || key == "background-color") diagram_colour(value, &st.fill);
        else if (key == "stroke" || key == "border-color") diagram_colour(value, &st.stroke);
        else if (key == "color") diagram_colour(value, &st.text);
        else if (key == "stroke-width" || key == "border-width") {
            const float v = std::strtof(std::string(value).c_str(), nullptr);
            if (v >= 0 && v < 100) st.width = v;
        } else if (key == "stroke-dasharray") {
            std::string v(value);
            for (char& c : v)
                if (c == ',') c = ' ';
            const char* p = v.c_str();
            for (;;) {
                char* end = nullptr;
                const float x = std::strtof(p, &end);
                if (end == p) break;
                if (x >= 0 && x < 1000) st.dash.push_back(x);
                p = end;
            }
        } else if (key == "opacity") {
            st.opacity = std::clamp(std::strtof(std::string(value).c_str(), nullptr), 0.0f, 1.0f);
        } else if (key == "arrow-start") {
            st.head_from = head_named(value);
        } else if (key == "arrow-end") {
            st.head_to = head_named(value);
        } else if (key == "text-start") {
            st.word_from = diagram_label(value).front();
        } else if (key == "text-end") {
            st.word_to = diagram_label(value).front();
        } else if (key == "font-weight") {
            st.bold = value == "bold" || (value.size() >= 3 && value[0] >= '6');
        }
    }
    return st;
}

std::vector<std::string> diagram_names(std::string_view list) {
    std::vector<std::string> out;
    bool quoted = false;
    for (size_t from = 0, i = 0; i <= list.size(); ++i) {
        if (i < list.size() && list[i] == '"') quoted = !quoted;
        if (i < list.size() && (list[i] != ',' || quoted)) continue;
        if (const std::string_view name = diagram_trim(list.substr(from, i - from)); !name.empty()) out.emplace_back(name);
        from = i + 1;
    }
    return out;
}

bool diagram_css_line(std::string_view rest, std::vector<std::string>* names, DiagramCss* css) {
    rest = diagram_trim(rest);
    bool quoted = false;
    size_t end = 0;
    for (; end < rest.size() && (quoted || (rest[end] != ' ' && rest[end] != '\t')); ++end)
        if (rest[end] == '"') quoted = !quoted;
    *names = diagram_names(rest.substr(0, end));
    *css = diagram_css(rest.substr(end));
    return end < rest.size();
}

// ---------------------------------------------------------------- the font

DiagramFont::~DiagramFont() {
    for (Fallback& f : fallbacks_)
        if (f.face) FT_Done_Face(f.face);
    if (face_) FT_Done_Face(face_);
    if (lib_) FT_Done_FreeType(lib_);
}

bool DiagramFont::open(const std::string& path, int index, const std::vector<FontFile>& fallbacks) {
    if (same(path, index, fallbacks) && (face_ || lib_)) return face_ != nullptr;
    if (face_) FT_Done_Face(face_), face_ = nullptr;
    for (Fallback& f : fallbacks_)
        if (f.face) FT_Done_Face(f.face);
    fallbacks_.clear();
    for (const FontFile& f : fallbacks) fallbacks_.push_back({f});
    fallback_files_ = fallbacks;
    glyphs_.clear();
    path_ = path, index_ = index;
    if (!lib_ && FT_Init_FreeType(&lib_)) {
        lib_ = nullptr;
        return false;
    }
    if (path.empty() || FT_New_Face(lib_, path.c_str(), index, &face_) || !FT_IS_SCALABLE(face_)) {
        if (face_) FT_Done_Face(face_);
        face_ = nullptr;
        return false;
    }
    units_ = face_->units_per_EM ? static_cast<float>(face_->units_per_EM) : 1000;
    ascent_ = face_->ascender / units_, descent_ = -face_->descender / units_;
    if (!(ascent_ > 0.3f && ascent_ < 2) || !(descent_ >= 0 && descent_ < 1)) ascent_ = 0.8f, descent_ = 0.2f;
    return true;
}

namespace {

struct Outliner {
    RasterPath* out;
    float k;  // ems to a font unit
    bool open = false;
};
int ft_move(const FT_Vector* to, void* user) {
    Outliner& o = *static_cast<Outliner*>(user);
    if (o.open) o.out->close();
    o.out->move_to(to->x * o.k, -to->y * o.k);
    o.open = true;
    return 0;
}
int ft_line(const FT_Vector* to, void* user) {
    Outliner& o = *static_cast<Outliner*>(user);
    o.out->line_to(to->x * o.k, -to->y * o.k);
    return 0;
}
int ft_conic(const FT_Vector* c, const FT_Vector* to, void* user) {
    Outliner& o = *static_cast<Outliner*>(user);
    o.out->quad_to(c->x * o.k, -c->y * o.k, to->x * o.k, -to->y * o.k);
    return 0;
}
int ft_cubic(const FT_Vector* c1, const FT_Vector* c2, const FT_Vector* to, void* user) {
    Outliner& o = *static_cast<Outliner*>(user);
    o.out->cubic_to(c1->x * o.k, -c1->y * o.k, c2->x * o.k, -c2->y * o.k, to->x * o.k, -to->y * o.k);
    return 0;
}

}  // namespace

FT_Face DiagramFont::face_for(u32 cp, unsigned* gi, float* units) const {
    if ((*gi = FT_Get_Char_Index(face_, cp))) {
        *units = units_;
        return face_;
    }
    auto has = [&](Fallback& f) {
        if (!f.tried) {
            f.tried = true;
            if (FT_New_Face(lib_, f.file.path.c_str(), f.file.index, &f.face) || !FT_IS_SCALABLE(f.face)) {
                if (f.face) FT_Done_Face(f.face);
                f.face = nullptr;
            } else {
                f.units = f.face->units_per_EM ? static_cast<float>(f.face->units_per_EM) : 1000;
            }
        }
        if (!f.face || !(*gi = FT_Get_Char_Index(f.face, cp))) return false;
        *units = f.units;
        return true;
    };
    for (Fallback& f : fallbacks_)
        if (has(f)) return f.face;
    if (cp < 0x20) return nullptr;
    for (const FontFile& file : font_fallbacks_for(cp)) {
        if (std::ranges::any_of(fallbacks_, [&](const Fallback& f) { return f.file == file; })) continue;
        fallbacks_.push_back({file});
        if (has(fallbacks_.back())) return fallbacks_.back().face;
    }
    return nullptr;
}

const DiagramFont::Glyph& DiagramFont::glyph(u32 cp) const {
    Glyph& g = glyphs_[cp];
    if (g.done) return g;
    g.done = true;
    const u32 base = cp & 0x7FFFFFFF;
    const bool bold = cp >> 31;
    const u32 w = cp_width(base);
    g.advance = 0.6f * static_cast<float>(w);
    if (!face_) {
        if (w && base != ' ') g.shape.rect(0.08f, -0.7f, 0.6f * w - 0.16f, 0.7f, 0);
        return g;
    }
    unsigned gi = 0;
    float units = units_;
    FT_Face face = face_for(base, &gi, &units);
    if (!face) {
        // In no font: a box, as wide as the character is (a space is a space).
        if (w && base != ' ' && base >= 0x20) {
            const float x0 = 0.1f, x1 = 0.6f * static_cast<float>(w) - 0.1f, y0 = -0.72f, y1 = 0.02f, t = 0.06f;
            const RasterPoint outer[] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, inner[] = {{x0 + t, y0 + t}, {x0 + t, y1 - t}, {x1 - t, y1 - t}, {x1 - t, y0 + t}};
            g.shape.polygon(outer, 4);
            g.shape.polygon(inner, 4);
        }
        return g;
    }
    // In the font's own units, unhinted: the same outline on every system,
    // at every size.
    if (FT_Load_Glyph(face, gi, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP)) return g;
    g.advance = face->glyph->advance.x / units;
    if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) return g;
    FT_Outline& ol = face->glyph->outline;
    if (bold) FT_Outline_Embolden(&ol, static_cast<FT_Pos>(units / 28));
    FT_Outline_Funcs fns{};
    fns.move_to = ft_move, fns.line_to = ft_line, fns.conic_to = ft_conic, fns.cubic_to = ft_cubic;
    Outliner o{&g.shape, 1 / units};
    FT_Outline_Decompose(&ol, &fns, &o);
    if (o.open) g.shape.close();
    if (bold) g.advance += 1 / 28.0f;
    return g;
}

float DiagramFont::width(std::string_view text, float size, bool bold) const {
    float w = 0;
    const u8* p = reinterpret_cast<const u8*>(text.data());
    for (size_t i = 0; i < text.size();) {
        const Decoded d = decode_utf8(p + i, text.size() - i);
        i += d.len ? d.len : 1;
        if (d.cp == kDiagramBold) bold = !bold;
        if (d.cp == kDiagramBold || d.cp == kDiagramItalic) continue;
        w += glyph(d.cp | (bold ? 0x80000000u : 0)).advance;
    }
    return w * size;
}

void DiagramFont::outline(std::string_view text, float x, float y, float size, bool bold, RasterPath* out) const {
    const u8* p = reinterpret_cast<const u8*>(text.data());
    bool italic = false;
    for (size_t i = 0; i < text.size();) {
        const Decoded d = decode_utf8(p + i, text.size() - i);
        i += d.len ? d.len : 1;
        if (d.cp == kDiagramBold) bold = !bold;
        if (d.cp == kDiagramItalic) italic = !italic;
        if (d.cp == kDiagramBold || d.cp == kDiagramItalic) continue;
        const Glyph& g = glyph(d.cp | (bold ? 0x80000000u : 0));
        // (italic: the upright outline slanted, a fifth of its height across)
        const float slant = italic ? 0.2f : 0;
        auto px = [&](const float* q) { return x + (q[0] - q[1] * slant) * size; };
        size_t at = 0;
        for (const u8 v : g.shape.verbs) {
            const float* q = g.shape.pts.data() + at;
            switch (v) {
                case RasterPath::kMove: out->move_to(px(q), y + q[1] * size), at += 2; break;
                case RasterPath::kLine: out->line_to(px(q), y + q[1] * size), at += 2; break;
                case RasterPath::kQuad: out->quad_to(px(q), y + q[1] * size, px(q + 2), y + q[3] * size), at += 4; break;
                case RasterPath::kCubic:
                    out->cubic_to(px(q), y + q[1] * size, px(q + 2), y + q[3] * size, px(q + 4), y + q[5] * size);
                    at += 6;
                    break;
                default: out->close(); break;
            }
        }
        x += g.advance * size;
    }
}

// ---------------------------------------------------------------- the drawing

void Drawing::shape(RasterPath p, DiagramColour fill, DiagramColour stroke, float width, std::vector<float> dash, u8 cap) {
    DiagramItem it;
    it.path = std::move(p);
    it.fill = fill, it.stroke = stroke, it.width = width;
    it.dash = std::move(dash);
    it.cap = cap;
    items.push_back(std::move(it));
}

void Drawing::text(std::string_view s, float x, float baseline, float size, DiagramColour c, const DiagramFont& font, int align, bool bold) {
    if (s.empty()) return;
    DiagramItem it;
    it.kind = DiagramItem::kText;
    it.text = std::string(s);
    const float wide = font.width(s, size, bold);
    it.x = align == 1 ? x - wide / 2 : align == 2 ? x - wide : x;
    it.y = baseline, it.size = size, it.bold = bold;
    it.fill = c;
    items.push_back(std::move(it));
}

void diagram_paint(const Drawing& d, float scale, const DiagramFont& font, RasterImage* out) {
    for (const DiagramItem& it : d.items) {
        if (it.kind == DiagramItem::kText) {
            RasterPath p;
            font.outline(it.text, it.x, it.y, it.size, it.bold, &p);
            if (it.italic)
                for (size_t i = 0; i < p.pts.size(); i += 2) p.pts[i] += (it.y - p.pts[i + 1]) * 0.2f;
            const float c[4] = {it.fill.r, it.fill.g, it.fill.b, it.fill.a};
            out->fill(raster_flatten(p, scale, 0, 0, 0.04f), c);
            continue;
        }
        if (!it.fill.none()) {
            const float c[4] = {it.fill.r, it.fill.g, it.fill.b, it.fill.a};
            out->fill(raster_flatten(it.path, scale, 0, 0), c);
        }
        if (!it.stroke.none() && it.width > 0) {
            RasterLines l = raster_flatten(it.path, scale, 0, 0);
            if (!it.dash.empty()) {
                std::vector<float> dash = it.dash;
                for (float& v : dash) v *= scale;
                l = raster_dash(l, dash.data(), dash.size());
            }
            RasterStroke st;
            st.width = it.width * scale;
            st.cap = it.cap, st.join = it.join;
            const float c[4] = {it.stroke.r, it.stroke.g, it.stroke.b, it.stroke.a};
            out->fill(raster_stroke(l, st), c);
        }
    }
}

void diagram_opaque(RasterImage& img, const DiagramPalette& pal) {
    std::vector<u8>& px = img.pixels();
    const float bg[3] = {pal.bg[0] * 255, pal.bg[1] * 255, pal.bg[2] * 255};
    for (size_t k = 0; k + 3 < px.size(); k += 4) {
        const float a = px[k + 3] / 255.f;
        for (int c = 0; c < 3; ++c) px[k + static_cast<size_t>(c)] = static_cast<u8>(std::min(255.f, px[k + static_cast<size_t>(c)] + bg[c] * (1 - a)));
        px[k + 3] = 255;
    }
}

float diagram_scale(const Drawing& d, float density, float side) { return std::min({density, side / std::max(1.0f, d.w), side / std::max(1.0f, d.h)}); }

RasterImage diagram_raster(const Drawing& d, float scale, const DiagramFont& font, const DiagramPalette* over) {
    RasterImage img(std::max(1, static_cast<int>(std::ceil(d.w * scale))), std::max(1, static_cast<int>(std::ceil(d.h * scale))));
    diagram_paint(d, scale, font, &img);
    if (over) diagram_opaque(img, *over);
    return img;
}

std::string DiagramGeometry::dump() const {
    std::string out;
    char buf[160];
    if (edges >= 0) out += "edges " + std::to_string(edges) + "\n";
    for (const Box& b : boxes) {
        std::snprintf(buf, sizeof buf, " %.1f %.1f %.1f %.1f\n", b.x, b.y, b.w, b.h);
        out += b.kind + " " + b.name + buf;
    }
    for (const Line& l : lines) {
        out += "edge " + l.from + " " + l.to;
        for (const RasterPoint& p : l.pts) {
            std::snprintf(buf, sizeof buf, " %.1f,%.1f", p.x, p.y);
            out += buf;
        }
        out += "\n";
    }
    return out;
}

// ---------------------------------------------------------------- Mermaid's text

std::string_view diagram_trim(std::string_view s) { return str_trim(s, " \t\r"); }

void diagram_split(std::string_view line, bool* in_note, std::vector<std::string>* out) {
    const auto add = [&](std::string_view s) {
        if (s = diagram_trim(s); !s.empty()) out->emplace_back(s);
    };
    const std::string low = str_lower(diagram_trim(line));
    if (*in_note) {
        *in_note = low != "end note";
        return add(line);
    }
    if (low.starts_with("note ") && low.find(" of ") != std::string::npos && low.find(':') == std::string::npos) {
        *in_note = true;
        return add(line);
    }
    // (#999; at the end of a style is a colour, elsewhere a character's number)
    const auto entity = [&](size_t from, size_t semi) {
        size_t at = semi;
        while (at > from && std::isalnum(static_cast<unsigned char>(line[at - 1]))) --at;
        if (at == semi || at == from) return false;
        const std::string_view name = line.substr(at, semi - at);
        const char mark = line[at - 1];
        if (mark == '#' && std::ranges::all_of(name, [](char c) { return c >= '0' && c <= '9'; })) {
            const std::string s = str_lower(diagram_trim(line.substr(from, semi - from)));
            return !s.starts_with("style ") && !s.starts_with("classdef ") && !s.starts_with("linkstyle ");
        }
        std::string is;
        return (mark == '#' || mark == '&') && (entity_at("&" + std::string(name) + ";", &is) || (mark == '#' && entity_at("&#" + std::string(name) + ";", &is)));
    };
    bool quoted = false;
    size_t from = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"') quoted = !quoted;
        if (line[i] != ';' || quoted || entity(from, i)) continue;
        add(line.substr(from, i - from));
        from = i + 1;
    }
    add(line.substr(from));
}

std::vector<std::string> diagram_statements(std::string_view src, bool split_semicolons, std::string* title) {
    std::vector<std::string> out;
    bool first = true, front = false, in_note = false;
    for (size_t at = 0; at <= src.size();) {
        const size_t nl = src.find('\n', at);
        std::string_view l = src.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at);
        at = nl == std::string_view::npos ? src.size() + 1 : nl + 1;
        // (front matter, --- to ---, at the top: only its title is read)
        if (first && diagram_trim(l).empty()) continue;
        if (first && diagram_trim(l) == "---") {
            first = false, front = true;
            continue;
        }
        first = false;
        if (front) {
            if (diagram_trim(l) == "---") front = false;
            else if (const std::string_view t = diagram_trim(l); title && t.starts_with("title:")) {
                std::string_view v = diagram_trim(t.substr(6));
                if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
                *title = std::string(v);
            }
            continue;
        }
        if (const size_t c = l.find("%%"); c != std::string_view::npos) l = l.substr(0, c);
        if (split_semicolons) diagram_split(l, &in_note, &out);
        else if (!diagram_trim(l).empty()) out.emplace_back(diagram_trim(l));
    }
    return out;
}

std::vector<DiagramLine> diagram_lines(std::string_view src, std::string* title) {
    std::vector<DiagramLine> out;
    bool first = true, front = false;
    int no = 0;
    for (size_t at = 0; at <= src.size();) {
        const size_t nl = src.find('\n', at);
        std::string_view l = src.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at);
        at = nl == std::string_view::npos ? src.size() + 1 : nl + 1;
        ++no;
        // (front matter as diagram_statements() reads it)
        if (first && diagram_trim(l).empty()) continue;
        if (first && diagram_trim(l) == "---") {
            first = false, front = true;
            continue;
        }
        first = false;
        if (front) {
            if (diagram_trim(l) == "---") front = false;
            else if (const std::string_view t = diagram_trim(l); title && t.starts_with("title:")) {
                std::string_view v = diagram_trim(t.substr(6));
                if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
                *title = std::string(v);
            }
            continue;
        }
        if (const size_t c = l.find("%%"); c != std::string_view::npos) l = l.substr(0, c);
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t' || l.back() == '\r')) l.remove_suffix(1);
        if (!diagram_trim(l).empty()) out.push_back({no, std::string(l)});
    }
    return out;
}

std::vector<std::string> diagram_label(std::string_view s) {
    s = diagram_trim(s);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    bool markdown = false;
    if (s.size() >= 2 && s.front() == '`' && s.back() == '`') s = s.substr(1, s.size() - 2), markdown = true;
    std::string t(s);
    auto replace = [&](std::string_view from, std::string_view to) {
        for (size_t at = 0; (at = t.find(from, at)) != std::string::npos; at += to.size()) t.replace(at, from.size(), to);
    };
    for (const char* br : {"<br/>", "<br />", "<br>", "<BR>", "<BR/>", "\\n"}) replace(br, "\n");
    if (markdown) {  // (**bold** and __bold__, *italic*: the font's marks for them, kDiagramBold and kDiagramItalic)
        replace("**", "\x02"), replace("__", "\x02");
        if (std::ranges::count(t, '*') % 2 == 0) replace("*", "\x03");
    }
    // Its entities, HTML's (&quot; &#9829;) and Mermaid's own (#quot; #9829;),
    // each read once: &amp;lt; is "&lt;".
    std::string plain;
    for (size_t i = 0; i < t.size();) {
        const std::string_view rest = std::string_view(t).substr(i);
        size_t n = entity_at(rest, &plain, " ");
        if (!n && rest[0] == '#') {
            const bool number = rest.size() > 1 && std::isdigit(static_cast<unsigned char>(rest[1]));
            n = entity_at("&" + std::string(rest.substr(number ? 0 : 1, 12)), &plain, " ");
            if (n && number) --n;
        }
        if (!n) plain += t[i], n = 1;
        i += n;
    }
    t = std::move(plain);
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t nl = t.find('\n', at);
        out.emplace_back(diagram_trim(std::string_view(t).substr(at, nl == std::string::npos ? std::string::npos : nl - at)));
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    return out;
}

std::vector<std::string> diagram_wrap(const std::vector<std::string>& lines, float most, float size, const DiagramFont& font) {
    std::vector<std::string> out;
    for (const std::string& l : lines) {
        if (font.width(l, size) <= most) {
            out.push_back(l);
            continue;
        }
        std::string row;
        size_t at = 0;
        while (at < l.size()) {
            size_t sp = l.find(' ', at);
            if (sp == std::string::npos) sp = l.size();
            const std::string word = l.substr(at, sp - at);
            at = sp + 1;
            const std::string with = row.empty() ? word : row + " " + word;
            if (font.width(with, size) <= most) {
                row = with;
                continue;
            }
            if (!row.empty()) out.push_back(row), row.clear();
            // A word longer than the line: broken where it must be.
            std::string part;
            const u8* p = reinterpret_cast<const u8*>(word.data());
            for (size_t i = 0; i < word.size();) {
                const Decoded d = decode_utf8(p + i, word.size() - i);
                const size_t len = d.len ? d.len : 1;
                const std::string next = part + word.substr(i, len);
                if (!part.empty() && font.width(next, size) > most) out.push_back(part), part = word.substr(i, len);
                else part = next;
                i += len;
            }
            row = part;
        }
        out.push_back(row);
    }
    // Bold and italic carried over the breaks: each row closes what is open
    // at its end, and the next opens it again.
    bool bold = false, italic = false;
    for (std::string& row : out) {
        const std::string open = std::string(bold ? "\x02" : "") + (italic ? "\x03" : "");
        for (const char c : row) {
            if (c == '\x02') bold = !bold;
            if (c == '\x03') italic = !italic;
        }
        row = open + row + (bold ? "\x02" : "") + (italic ? "\x03" : "");
    }
    return out;
}

// ---------------------------------------------------------------- shapes

namespace {

// Parts of shapes, in units.
constexpr float kFolderTab = 9, kCubeDepth = 9, kCalloutTail = 11, kStackStep = 5, kMarkGap = 4;

// How tall a shape's mark is, in one whose words are under it (0: none).
float mark_height(u8 shape) {
    return shape == kShapeActor ? 38.0f : shape == kShapeInterface ? 20.0f : shape == kShapeBoundary || shape == kShapeControl || shape == kShapeEntity ? 30.0f : 0.0f;
}

}  // namespace

void diagram_shape(u8 shape, float x, float y, float w, float h, float u, RasterPath* out) {
    auto poly = [&](std::initializer_list<RasterPoint> pts) { out->polygon(pts.begin(), pts.size()); };
    switch (shape) {
        case kShapeRound: out->rect(x, y, w, h, std::min(h / 2, 10 * u)); break;
        case kShapeState: out->rect(x, y, w, h, std::min(h / 2, 9 * u)); break;
        case kShapeStadium: out->rect(x, y, w, h, h / 2); break;
        case kShapeSubroutine:
        case kShapeBar: out->rect(x, y, w, h, shape == kShapeBar ? std::min(w, h) / 2 : 0); break;
        case kShapeNote: out->rect(x, y, w, h, 2 * u); break;
        case kShapeCircle:
        case kShapeDoubleCircle:
        case kShapeStart:
        case kShapeEnd: out->ellipse(x + w / 2, y + h / 2, w / 2, h / 2); break;
        case kShapeDiamond: poly({{x + w / 2, y}, {x + w, y + h / 2}, {x + w / 2, y + h}, {x, y + h / 2}}); break;
        case kShapeHexagon: {
            const float i = std::min(h / 4, w / 3);
            poly({{x + i, y}, {x + w - i, y}, {x + w, y + h / 2}, {x + w - i, y + h}, {x + i, y + h}, {x, y + h / 2}});
            break;
        }
        case kShapeLeanRight:
        case kShapeLeanLeft:
        case kShapeTrapezoid:
        case kShapeTrapezoidAlt: {
            const float s = std::min(h * 0.35f, w / 4);
            if (shape == kShapeLeanRight) poly({{x + s, y}, {x + w, y}, {x + w - s, y + h}, {x, y + h}});
            else if (shape == kShapeLeanLeft) poly({{x, y}, {x + w - s, y}, {x + w, y + h}, {x + s, y + h}});
            else if (shape == kShapeTrapezoid) poly({{x + s, y}, {x + w - s, y}, {x + w, y + h}, {x, y + h}});
            else poly({{x, y}, {x + w, y}, {x + w - s, y + h}, {x + s, y + h}});
            break;
        }
        case kShapeAsymmetric: poly({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x + std::min(h / 4, w / 4), y + h / 2}}); break;
        case kShapeCylinder: {
            const float rx = w / 2, ry = std::min(h / 4, rx / (2.5f + w / (50 * u)));
            out->arc(x + rx, y + ry, rx, ry, 3.14159265f, 6.28318531f);
            out->line_to(x + w, y + h - ry);
            out->arc(x + rx, y + h - ry, rx, ry, 0, 3.14159265f);
            out->close();
            break;
        }
        case kShapeEllipse: out->ellipse(x + w / 2, y + h / 2, w / 2, h / 2); break;
        case kShapeFolder: {
            const float t = kFolderTab * u, tab = std::min(w * 0.4f, 60 * u);
            poly({{x, y}, {x + tab, y}, {x + tab + t * 0.7f, y + t}, {x + w, y + t}, {x + w, y + h}, {x, y + h}});
            break;
        }
        case kShapeCloud: {
            const auto at = [&](float px, float py) { return RasterPoint{x + px * w, y + py * h}; };
            static const float kCloud[][6] = {{0.03f, 0.88f, -0.03f, 0.7f, 0.02f, 0.57f},  {0.04f, 0.45f, 0.1f, 0.39f, 0.17f, 0.39f}, {0.16f, 0.16f, 0.31f, 0.04f, 0.42f, 0.12f},
                                              {0.51f, -0.05f, 0.73f, -0.03f, 0.78f, 0.2f}, {0.91f, 0.19f, 0.98f, 0.32f, 0.95f, 0.45f}, {1.04f, 0.57f, 1, 0.85f, 0.82f, 0.87f},
                                              {0.71f, 1.03f, 0.51f, 1.03f, 0.43f, 0.93f},  {0.34f, 1.02f, 0.22f, 0.99f, 0.18f, 0.88f}};
            const RasterPoint from = at(0.18f, 0.88f);
            out->move_to(from.x, from.y);
            for (const auto& c : kCloud) {
                const RasterPoint a = at(c[0], c[1]), b = at(c[2], c[3]), to = at(c[4], c[5]);
                out->cubic_to(a.x, a.y, b.x, b.y, to.x, to.y);
            }
            out->close();
            break;
        }
        case kShapeQueue: {
            const float ry = h / 2, rx = std::min(w / 4, h / 5);
            out->arc(x + w - rx, y + ry, rx, ry, -1.57079633f, 1.57079633f);
            out->line_to(x + rx, y + h);
            out->arc(x + rx, y + ry, rx, ry, 1.57079633f, 4.71238898f);
            out->close();
            break;
        }
        case kShapeDocument: {
            const float d = std::min(h * 0.14f, 9 * u), foot = y + h - d;
            out->move_to(x, y), out->line_to(x + w, y), out->line_to(x + w, foot);
            out->cubic_to(x + w * 0.75f, foot - d * 1.4f, x + w * 0.6f, foot - d * 0.4f, x + w / 2, foot);
            out->cubic_to(x + w * 0.35f, foot + d * 0.8f, x + w * 0.2f, foot + d * 1.6f, x, foot);
            out->close();
            break;
        }
        case kShapePage: {
            const float c = std::min(12 * u, w / 4);
            poly({{x, y}, {x + w - c, y}, {x + w, y + c}, {x + w, y + h}, {x, y + h}});
            break;
        }
        case kShapeCube: {
            const float d = kCubeDepth * u;
            poly({{x, y + d}, {x + d, y}, {x + w, y}, {x + w, y + h - d}, {x + w - d, y + h}, {x, y + h}});
            break;
        }
        case kShapePerson: {  // (the head's circle, cut where the shoulders are)
            const float r = 13 * u;
            out->arc(x + w / 2, y + r, r, r, 2.51879f, 6.90599f);
            out->close();
            out->rect(x, y + r * 1.58269f, w, h - r * 1.58269f, std::min(h / 3, 11 * u));
            break;
        }
        case kShapeStored: {
            const float c = std::min(w / 6, h / 4);
            out->move_to(x + c, y), out->line_to(x + w, y);
            out->cubic_to(x + w - c, y + h * 0.2f, x + w - c, y + h * 0.8f, x + w, y + h);
            out->line_to(x + c, y + h);
            out->cubic_to(x, y + h * 0.8f, x, y + h * 0.2f, x + c, y);
            out->close();
            break;
        }
        case kShapeStep: {
            const float s = std::min(h * 0.35f, w / 5);
            poly({{x, y}, {x + w - s, y}, {x + w, y + h / 2}, {x + w - s, y + h}, {x, y + h}, {x + s, y + h / 2}});
            break;
        }
        case kShapeCallout: {
            const float t = kCalloutTail * u, foot = y + h - t;
            poly({{x, y}, {x + w, y}, {x + w, foot}, {x + w * 0.62f, foot}, {x + w * 0.5f, y + h}, {x + w * 0.5f, foot}, {x, foot}});
            break;
        }
        case kShapeStack: out->rect(x, y + kStackStep * u, w - kStackStep * u, h - kStackStep * u); break;
        case kShapeActor: out->ellipse(x + w / 2, y + 7 * u, 6 * u, 6 * u); break;
        case kShapeInterface:
        case kShapeBoundary:
        case kShapeControl:
        case kShapeEntity: out->ellipse(x + w / 2 + (shape == kShapeBoundary ? 5 * u : 0), y + mark_height(shape) * u / 2, (mark_height(shape) / 2 - 1) * u, (mark_height(shape) / 2 - 1) * u); break;
        default: out->rect(x, y, w, h, std::min(h / 2, 3 * u)); break;
    }
}

bool diagram_shape_extra(u8 shape, float x, float y, float w, float h, float u, RasterPath* out) {
    switch (shape) {
        case kShapeSubroutine: {
            const float i = std::min(8 * u, w / 6);
            out->move_to(x + i, y), out->line_to(x + i, y + h);
            out->move_to(x + w - i, y), out->line_to(x + w - i, y + h);
            return true;
        }
        case kShapeCylinder: {
            const float rx = w / 2, ry = std::min(h / 4, rx / (2.5f + w / (50 * u)));
            out->arc(x + rx, y + ry, rx, ry, 3.14159265f, 0);
            return true;
        }
        case kShapeDoubleCircle: {
            const float i = std::min(4 * u, w / 6);
            out->ellipse(x + w / 2, y + h / 2, w / 2 - i, h / 2 - i);
            return true;
        }
        case kShapeComponent: {
            const float cx = x + w - 19 * u, cy = y + 6 * u;
            out->rect(cx, cy, 11 * u, 12 * u);
            out->rect(cx - 3 * u, cy + 2 * u, 6 * u, 3 * u);
            out->rect(cx - 3 * u, cy + 7 * u, 6 * u, 3 * u);
            return true;
        }
        case kShapeFolder: {
            const float t = kFolderTab * u;
            out->move_to(x, y + t), out->line_to(x + std::min(w * 0.4f, 60 * u) + t * 0.7f, y + t);
            return true;
        }
        case kShapeQueue: {
            const float ry = h / 2, rx = std::min(w / 4, h / 5);
            out->arc(x + w - rx, y + ry, rx, ry, 4.71238898f, 1.57079633f);
            return true;
        }
        case kShapePage: {
            const float c = std::min(12 * u, w / 4);
            out->move_to(x + w - c, y), out->line_to(x + w - c, y + c), out->line_to(x + w, y + c);
            return true;
        }
        case kShapeCube: {
            const float d = kCubeDepth * u;
            out->move_to(x, y + d), out->line_to(x + w - d, y + d), out->line_to(x + w - d, y + h);
            out->move_to(x + w - d, y + d), out->line_to(x + w, y);
            return true;
        }
        case kShapeStack: {
            const float o = kStackStep * u;
            out->move_to(x + o, y + o), out->line_to(x + o, y), out->line_to(x + w, y), out->line_to(x + w, y + h - o), out->line_to(x + w - o, y + h - o);
            return true;
        }
        case kShapeActor: {
            const float cx = x + w / 2, foot = y + mark_height(shape) * u;
            out->move_to(cx, y + 13 * u), out->line_to(cx, y + 25 * u);
            out->move_to(cx - 11 * u, y + 18 * u), out->line_to(cx + 11 * u, y + 18 * u);
            out->move_to(cx - 9 * u, foot - u), out->line_to(cx, y + 25 * u), out->line_to(cx + 9 * u, foot - u);
            return true;
        }
        case kShapeBoundary: {
            const float cy = y + mark_height(shape) * u / 2, left = x + w / 2 + 5 * u - (mark_height(shape) / 2 - 1) * u;
            out->move_to(left - 9 * u, cy - 9 * u), out->line_to(left - 9 * u, cy + 9 * u);
            out->move_to(left - 9 * u, cy), out->line_to(left, cy);
            return true;
        }
        case kShapeControl: {
            const float cx = x + w / 2, top = y + u;
            out->move_to(cx + 5 * u, top - 4 * u), out->line_to(cx, top), out->line_to(cx + 5 * u, top + 4 * u);
            return true;
        }
        case kShapeEntity: {
            const float cx = x + w / 2, foot = y + mark_height(shape) * u;
            out->move_to(cx - 12 * u, foot), out->line_to(cx + 12 * u, foot);
            return true;
        }
        default: return false;
    }
}

bool diagram_marked(u8 shape) { return mark_height(shape) > 0; }

DiagramVec diagram_shape_middle(u8 shape, float x, float y, float w, float h, float u) {
    DiagramVec m{x + w / 2, y + h / 2};
    switch (shape) {
        case kShapeCylinder: m.y += std::min(h / 4, w / 2 / (2.5f + w / (50 * u))) / 2; break;
        case kShapeQueue: m.x -= std::min(w / 4, h / 5) / 2; break;
        case kShapeComponent: m.x -= 7 * u; break;
        case kShapeFolder: m.y += kFolderTab * u / 2; break;
        case kShapeDocument: m.y -= 4 * u; break;
        case kShapePage: break;
        case kShapeCube: m.x -= kCubeDepth * u / 2, m.y += kCubeDepth * u / 2; break;
        case kShapePerson: m.y += 13 * u * 1.58269f / 2; break;
        case kShapeStack: m.x -= kStackStep * u / 2, m.y += kStackStep * u / 2; break;
        case kShapeCallout: m.y -= kCalloutTail * u / 2; break;
        default:
            if (mark_height(shape) > 0) m.y += (mark_height(shape) + kMarkGap) * u / 2;
            break;
    }
    return m;
}

DiagramVec diagram_shape_size(u8 shape, float tw, float th, float px, float py) {
    switch (shape) {
        case kShapeCircle:
        case kShapeDoubleCircle: {
            const float d = std::sqrt(tw * tw + th * th) + py * 1.2f + (shape == kShapeDoubleCircle ? py : 0);
            return {d, d};
        }
        case kShapeDiamond: {
            // The text's box (padded a little) within the diamond: a diamond
            // with half-diagonals a and b holds a box w by h when w / 2a +
            // h / 2b <= 1; this share of it goes across.
            // Never taller than wide: text taller than it is wide (blank
            // lines, say) is in a square one.
            const float bw = tw + px * 0.8f, bh = th + py * 0.8f, t = 0.38f;
            if (bh / t > bw / (1 - t)) return {bw + bh, bw + bh};
            return {bw / (1 - t), bh / t};
        }
        case kShapeStadium: {
            const float h = th + 2 * py;
            return {tw + 2 * px + h * 0.3f, h};
        }
        case kShapeHexagon: {
            const float h = th + 2 * py;
            return {tw + 2 * px + h * 0.5f, h};
        }
        case kShapeLeanRight:
        case kShapeLeanLeft:
        case kShapeTrapezoid:
        case kShapeTrapezoidAlt: {
            const float h = th + 2 * py;
            return {tw + 2 * px + h * 0.7f, h};
        }
        case kShapeAsymmetric: {
            const float h = th + 2 * py;
            return {tw + 2 * px + h * 0.25f, h};
        }
        case kShapeSubroutine: return {tw + 3 * px, th + 2 * py};
        case kShapeCylinder: {
            const float w = tw + 2 * px;
            return {w, th + 2 * py + w / 2 / (2.5f + w / (50 * px / 15)) * 1.6f};
        }
        case kShapeEllipse: return {tw * 1.2f + 2 * px, th * 1.3f + 2 * py};
        case kShapeCloud: return {tw * 1.3f + 2 * px, th * 1.4f + 3.2f * py};
        case kShapeStored:
        case kShapeStep: {
            const float h = th + 2 * py;
            return {tw + 2 * px + h * 0.7f, h};
        }
        case kShapeQueue: {
            const float h = th + 2 * py;
            return {tw + 2 * px + h * 0.6f, h};
        }
        case kShapeComponent: return {tw + 2 * px + 14 * px / 15, th + 2.4f * py};
        case kShapeFolder: return {tw + 2 * px, th + 2 * py + kFolderTab * px / 15};
        case kShapeDocument: return {tw + 2 * px, th + 2 * py + 9 * px / 15};
        case kShapePage: return {tw + 2 * px + 6 * px / 15, th + 2 * py};
        case kShapeCube: return {tw + 2 * px + kCubeDepth * px / 15, th + 2 * py + kCubeDepth * px / 15};
        case kShapePerson: return {std::max(tw + 2 * px, 54 * px / 15), th + 2 * py + 13 * px / 15 * 1.58269f};
        case kShapeStack: return {tw + 2 * px + kStackStep * px / 15, th + 2 * py + kStackStep * px / 15};
        case kShapeCallout: return {tw + 2 * px, th + 2 * py + kCalloutTail * px / 15};
        case kShapeText: return {tw + px * 0.6f, th + py * 0.6f};
        case kShapeActor:
        case kShapeInterface:
        case kShapeBoundary:
        case kShapeControl:
        case kShapeEntity: return {std::max(tw + 8 * px / 15, 44 * px / 15), th + (mark_height(shape) + kMarkGap) * px / 15};
        default: return {tw + 2 * px, th + 2 * py};
    }
}

DiagramVec diagram_shape_hit(u8 shape, float x, float y, float w, float h, float u, DiagramVec from, DiagramVec to) {
    RasterPath p;
    // (a mark with its words under it, or things one behind another: their whole box)
    diagram_shape(mark_height(shape) > 0 || shape == kShapeStack ? static_cast<u8>(kShapeText) : shape, x, y, w, h, u, &p);
    const RasterLines l = raster_flatten(p, 1, 0, 0, 0.02f);
    double best = 2;
    DiagramVec hit = to;
    const double dx = to.x - from.x, dy = to.y - from.y;
    for (size_t f = 0; f < l.figures(); ++f) {
        const size_t s = l.starts[f], e = l.end_of(f);
        for (size_t i = s; i < e; ++i) {
            const RasterPoint a = l.pts[i], b = l.pts[i + 1 < e ? i + 1 : s];
            const double ex = b.x - a.x, ey = b.y - a.y;
            const double den = dx * ey - dy * ex;
            if (std::fabs(den) < 1e-12) continue;
            const double t = ((a.x - from.x) * ey - (a.y - from.y) * ex) / den;
            const double v = ((a.x - from.x) * dy - (a.y - from.y) * dx) / den;
            if (t >= 0 && t <= 1 && v >= 0 && v <= 1 && t < best) {
                best = t;
                hit = {static_cast<float>(from.x + dx * t), static_cast<float>(from.y + dy * t)};
            }
        }
    }
    return hit;
}

// ---------------------------------------------------------------- lines

float diagram_head_length(u8 head, float size) {
    switch (head) {
        case kHeadArrow: return size * 0.85f;
        case kHeadCircle: return size * 0.42f;
        case kHeadCross: return size * 0.42f;
        case kHeadTriangle: return size * 1.35f;
        case kHeadDiamond:
        case kHeadHollowDiamond: return size * 1.7f;
        case kHeadRing: return size * 0.8f;
        case kHeadBox:
        case kHeadHollowBox: return size * 0.8f;
        case kHeadOne: return size * 1.4f;
        case kHeadZeroOrOne: return size * 1.7f;
        case kHeadOneOrMore: return size * 1.8f;
        case kHeadZeroOrMore: return size * 2.1f;
        default: return 0;
    }
}

float diagram_head(Drawing& d, u8 head, DiagramVec tip, DiagramVec dir, float size, DiagramColour c, float width) {
    const DiagramVec n{-dir.y, dir.x};
    auto at = [&](float back, float across) { return RasterPoint{tip.x - dir.x * back + n.x * across, tip.y - dir.y * back + n.y * across}; };
    switch (head) {
        case kHeadArrow: {
            const float l = size, half = size * 0.42f;
            const RasterPoint pts[] = {{tip.x, tip.y},
                                       {tip.x - dir.x * l + n.x * half, tip.y - dir.y * l + n.y * half},
                                       {tip.x - dir.x * l * 0.82f, tip.y - dir.y * l * 0.82f},
                                       {tip.x - dir.x * l - n.x * half, tip.y - dir.y * l - n.y * half}};
            RasterPath p;
            p.polygon(pts, 4);
            d.shape(std::move(p), c, c, width * 0.6f);
            break;
        }
        case kHeadOpen: {
            const float l = size, half = size * 0.42f;
            RasterPath p;
            p.move_to(tip.x - dir.x * l + n.x * half, tip.y - dir.y * l + n.y * half);
            p.line_to(tip.x, tip.y);
            p.line_to(tip.x - dir.x * l - n.x * half, tip.y - dir.y * l - n.y * half);
            d.shape(std::move(p), {}, c, width, {}, RasterStroke::kRound);
            break;
        }
        case kHeadCircle: {
            const float r = size * 0.32f;
            RasterPath p;
            p.ellipse(tip.x - dir.x * r, tip.y - dir.y * r, r, r);
            d.shape(std::move(p), c);
            break;
        }
        case kHeadCross: {
            const float r = size * 0.3f;
            const DiagramVec m{tip.x - dir.x * r * 1.4f, tip.y - dir.y * r * 1.4f};
            RasterPath p;
            p.move_to(m.x - (dir.x + n.x) * r, m.y - (dir.y + n.y) * r), p.line_to(m.x + (dir.x + n.x) * r, m.y + (dir.y + n.y) * r);
            p.move_to(m.x - (dir.x - n.x) * r, m.y - (dir.y - n.y) * r), p.line_to(m.x + (dir.x - n.x) * r, m.y + (dir.y - n.y) * r);
            d.shape(std::move(p), {}, c, width * 1.2f, {}, RasterStroke::kRound);
            break;
        }
        case kHeadTriangle:
        case kHeadDiamond:
        case kHeadHollowDiamond:
        case kHeadBox:
        case kHeadHollowBox: {
            // (hollow ones are clear: their line stops at them)
            const float l = diagram_head_length(head, size), half = head == kHeadTriangle ? size * 0.68f : head == kHeadBox || head == kHeadHollowBox ? l / 2 : size * 0.5f;
            RasterPath p;
            if (head == kHeadTriangle) {
                const RasterPoint pts[] = {at(0, 0), at(l, half), at(l, -half)};
                p.polygon(pts, 3);
            } else if (head == kHeadBox || head == kHeadHollowBox) {
                const RasterPoint pts[] = {at(0, half), at(l, half), at(l, -half), at(0, -half)};
                p.polygon(pts, 4);
            } else {
                const RasterPoint pts[] = {at(0, 0), at(l / 2, half), at(l, 0), at(l / 2, -half)};
                p.polygon(pts, 4);
            }
            d.shape(std::move(p), head == kHeadDiamond || head == kHeadBox ? c : DiagramColour{}, c, width);
            break;
        }
        case kHeadRing: {
            const float r = size * 0.4f;
            const RasterPoint m = at(r, 0);
            RasterPath p;
            p.ellipse(m.x, m.y, r, r);
            d.shape(std::move(p), {}, c, width);
            break;
        }
        case kHeadOne:
        case kHeadZeroOrOne:
        case kHeadOneOrMore:
        case kHeadZeroOrMore: {
            // From the node out: crow's feet (many) or a bar (one), then a
            // bar (at least one) or a ring (maybe none), on the line's end.
            const bool many = head == kHeadOneOrMore || head == kHeadZeroOrMore, zero = head == kHeadZeroOrOne || head == kHeadZeroOrMore;
            const float l = diagram_head_length(head, size), half = size * 0.6f, r = size * 0.36f;
            RasterPath p;
            auto line = [&](RasterPoint a, RasterPoint b) { p.move_to(a.x, a.y), p.line_to(b.x, b.y); };
            if (many) line(at(0, half), at(size * 1.1f, 0)), line(at(0, -half), at(size * 1.1f, 0));
            else line(at(size * 0.55f, half), at(size * 0.55f, -half));
            line(at(0, 0), at(zero ? l - 2 * r : l, 0));
            if (!zero) line(at(many ? size * 1.4f : size, half), at(many ? size * 1.4f : size, -half));
            d.shape(std::move(p), {}, c, width);
            if (zero) {
                const RasterPoint m = at(l - r, 0);
                RasterPath ring;
                ring.ellipse(m.x, m.y, r, r);
                d.shape(std::move(ring), {}, c, width);
            }
            break;
        }
        default: break;
    }
    return diagram_head_length(head, size);
}

void diagram_curve(const std::vector<DiagramVec>& pts, DiagramVec a0, DiagramVec a1, RasterPath* out, DiagramVec mid_axis) {
    const size_t n = pts.size();
    if (n == 0) return;
    out->move_to(pts[0].x, pts[0].y);
    if (n == 1) return;
    auto along = [](DiagramVec a, DiagramVec d) { return a.x * d.x + a.y * d.y; };
    std::vector<DiagramVec> t(n);
    for (size_t i = 0; i < n; ++i) {
        const DiagramVec prev = pts[i ? i - 1 : 0], next = pts[i + 1 < n ? i + 1 : n - 1];
        t[i] = {(next.x - prev.x) / (i == 0 || i + 1 == n ? 1.0f : 2.0f), (next.y - prev.y) / (i == 0 || i + 1 == n ? 1.0f : 2.0f)};
    }
    // The ends leave and arrive along their axes, as far along as the
    // next point is; a point between keeps its curve within the parts
    // either side of it (along the axis), so that it never doubles back.
    const bool axis = a0.x != 0 || a0.y != 0;
    if (axis) {
        // (an end leaving across the axis, from a diamond's corner, leaves
        // as far as half the way to the next point, even when that is not
        // the way it leaves)
        const DiagramVec m = mid_axis.x != 0 || mid_axis.y != 0 ? mid_axis : a0;
        auto leave = [&](DiagramVec a, DiagramVec d) {
            const float on = along(d, a);
            if (a.x == m.x && a.y == m.y) return on;
            return std::max(on, 0.5f * std::sqrt(d.x * d.x + d.y * d.y));
        };
        const float d0 = leave(a0, {pts[1].x - pts[0].x, pts[1].y - pts[0].y});
        t[0] = {a0.x * d0 * 1.5f, a0.y * d0 * 1.5f};
        const float d1 = leave(a1, {pts[n - 1].x - pts[n - 2].x, pts[n - 1].y - pts[n - 2].y});
        t[n - 1] = {a1.x * d1 * 1.5f, a1.y * d1 * 1.5f};
        a0 = m;
        const DiagramVec across{a0.y, -a0.x};
        for (size_t i = 1; i + 1 < n; ++i) {
            // (on a straight run along the axis: along it)
            const float before = std::fabs(along({pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y}, across));
            const float after = std::fabs(along({pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y}, across));
            if (before < 0.5f || after < 0.5f) {
                const float d = (std::fabs(along({pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y}, a0)) + std::fabs(along({pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y}, a0))) / 2;
                t[i] = {a0.x * d, a0.y * d};
            }
            const float gap = std::min(std::fabs(along({pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y}, a0)),
                                       std::fabs(along({pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y}, a0)));
            const float reach = std::fabs(along(t[i], a0)) / 3;
            if (reach > gap * 0.5f && reach > 0) {
                const float k = gap * 0.5f / reach;
                t[i] = {t[i].x * k, t[i].y * k};
            }
        }
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        const DiagramVec p = pts[i], q = pts[i + 1];
        out->cubic_to(p.x + t[i].x / 3, p.y + t[i].y / 3, q.x - t[i + 1].x / 3, q.y - t[i + 1].y / 3, q.x, q.y);
    }
}

std::vector<RasterPoint> diagram_sample(const RasterPath& p, int n) {
    const RasterLines l = raster_flatten(p, 1, 0, 0, 0.1f);
    std::vector<RasterPoint> out;
    if (l.pts.empty() || n < 2) return out;
    std::vector<double> at(l.pts.size(), 0);
    for (size_t i = 1; i < l.pts.size(); ++i) {
        const double dx = l.pts[i].x - l.pts[i - 1].x, dy = l.pts[i].y - l.pts[i - 1].y;
        at[i] = at[i - 1] + std::sqrt(dx * dx + dy * dy);  // (not hypot: the system's may differ from one to another)
    }
    size_t j = 0;
    for (int k = 0; k < n; ++k) {
        const double want = at.back() * k / (n - 1);
        while (j + 1 < at.size() && at[j + 1] < want) ++j;
        if (j + 1 >= at.size()) {
            out.push_back(l.pts.back());
            continue;
        }
        const double seg = at[j + 1] - at[j], t = seg > 0 ? (want - at[j]) / seg : 0;
        out.push_back({static_cast<float>(l.pts[j].x + (l.pts[j + 1].x - l.pts[j].x) * t), static_cast<float>(l.pts[j].y + (l.pts[j + 1].y - l.pts[j].y) * t)});
    }
    return out;
}

// ---------------------------------------------------------------- the kinds

std::shared_ptr<const void> DiagramKept::find(const std::string& key) const {
    std::lock_guard lock(mu_);
    for (const auto& [k, laid] : laid_)
        if (k == key) return ++found_, laid;
    return nullptr;
}

void DiagramKept::keep(std::string key, std::shared_ptr<const void> laid) {
    std::lock_guard lock(mu_);
    if (laid_.size() >= kMost) laid_.erase(laid_.begin());
    laid_.emplace_back(std::move(key), std::move(laid));
}

u32 DiagramKept::found() const {
    std::lock_guard lock(mu_);
    return found_;
}

u8 diagram_make(std::string_view source, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    *out = Drawing{};
    if (wavedrom_source(source)) return wavedrom_layout(source, style, out, err, geo) ? kDiagramDrawn : kDiagramError;
    if (source.starts_with("%%blocks")) return sysblocks_layout(source, style, out, err, geo) ? kDiagramDrawn : kDiagramError;
    if (hls_schedule_source(source)) return hls_schedule_layout(source, style, out, err, geo) ? kDiagramDrawn : kDiagramError;
    if (note_result_source(source)) return note_result_layout(source, style, out, err, geo) ? kDiagramDrawn : kDiagramError;
    if (memmap_source(source)) return memmap_layout(source, style, out, err, geo) ? kDiagramDrawn : kDiagramError;
    std::string title;
    const std::vector<std::string> st = diagram_statements(source, false, &title);
    if (st.empty()) {
        *err = "empty";
        return kDiagramError;
    }
    const std::string kind = str_lower(st[0].substr(0, st[0].find(' ')));
    bool ok = false;
    if (kind == "graph" || kind == "flowchart" || kind == "flowchart-elk") ok = flowchart_layout(diagram_statements(source, true), false, style, out, err, geo);
    else if (kind == "statediagram" || kind == "statediagram-v2") ok = flowchart_layout(diagram_statements(source, true), true, style, out, err, geo);
    else if (kind == "sequencediagram") ok = sequence_layout(diagram_statements(source, true), style, out, err, geo);
    else if (kind == "pie") ok = pie_layout(st, style, out, err, geo);
    else if (kind == "classdiagram" || kind == "classdiagram-v2") ok = classdiagram_layout(st, style, out, err, geo);
    else if (kind == "erdiagram") ok = erdiagram_layout(st, style, out, err, geo);
    else if (kind == "gantt") ok = gantt_layout(diagram_lines(source), style, out, err, geo);
    else if (kind == "timeline") ok = timeline_layout(diagram_lines(source), style, out, err, geo);
    else if (kind == "mindmap") ok = mindmap_layout(diagram_lines(source), style, out, err, geo);
    else {
        *err = st[0].substr(0, st[0].find(' ')) + " is not drawn yet: shown as text";
        return kDiagramNone;
    }
    if (!ok) return kDiagramError;
    // A title from the front matter, over it in the middle.
    if (!title.empty() && style.font) {
        const float size = style.size * 1.15f, tw = style.font->width(title, size, true);
        const float band = style.font->line(size) + style.unit() * 10;
        const float shift_x = tw > out->w ? (tw - out->w) / 2 : 0;
        for (DiagramItem& it : out->items) {
            for (size_t i = 0; i < it.path.pts.size(); i += 2) it.path.pts[i] += shift_x, it.path.pts[i + 1] += band;
            it.x += shift_x, it.y += band;
        }
        if (geo) {
            for (DiagramGeometry::Box& b : geo->boxes) b.x += shift_x, b.y += band;
            for (DiagramGeometry::Line& l : geo->lines)
                for (RasterPoint& p : l.pts) p.x += shift_x, p.y += band;
        }
        out->w = std::max(out->w, tw);
        out->h += band;
        out->text(title, out->w / 2, style.unit() * 4 + style.font->ascent(size), size, style.palette.of(kMdText), *style.font, 1, true);
    }
    return kDiagramDrawn;
}

}  // namespace blit

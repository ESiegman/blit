// Pictures of drawings, and treemaps drawn (treemapdraw.hpp).
#include "treemapdraw.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace blit {

Picture drawing_picture(const Drawing& d, const PictureStyle& s) {
    const float scale = std::min({std::max(1.0f, s.density), 4096 / std::max(1.0f, d.w), 4096 / std::max(1.0f, d.h)});
    RasterImage img(std::max(1, static_cast<int>(std::ceil(d.w * scale))), std::max(1, static_cast<int>(std::ceil(d.h * scale))));
    diagram_paint(d, scale, *s.font, &img);
    Picture out;
    out.w = img.w(), out.h = img.h();
    out.rgba = std::move(img.pixels());
    const float bg[3] = {s.palette.bg[0] * 255, s.palette.bg[1] * 255, s.palette.bg[2] * 255};
    for (size_t i = 0; i + 3 < out.rgba.size(); i += 4) {
        const float a = static_cast<float>(out.rgba[i + 3]) / 255.f;
        for (size_t c = 0; c < 3; ++c) out.rgba[i + c] = static_cast<u8>(std::min(255.f, static_cast<float>(out.rgba[i + c]) + bg[c] * (1 - a)));
        out.rgba[i + 3] = 255;
    }
    return out;
}

std::string text_to_fit(std::string text, float size, float room, bool bold, const DiagramFont& font) {
    if (font.width(text, size, bold) <= room) return text;
    while (!text.empty()) {
        do text.pop_back();
        while (!text.empty() && (static_cast<u8>(text.back()) & 0xC0) == 0x80);
        if (font.width(text + "\xE2\x80\xA6", size, bold) <= room) return text.size() < 3 ? std::string() : text + "\xE2\x80\xA6";
    }
    return text;
}

Drawing treemap_draw(std::string_view heading, const std::vector<TreemapBox>& boxes, float w, float h, const PictureStyle& s) {
    const DiagramFont& font = *s.font;
    const DiagramPalette& pal = s.palette;
    const float size = s.size, top = size * 2.2f;
    Drawing dr;
    dr.w = w, dr.h = h + top;
    dr.text(text_to_fit(std::string(heading), size, w - 8, true, font), 4, size * 1.4f, size, pal.of(kMdText), font, 0, true);
    static constexpr u8 kTints[] = {kMdSlice0, kMdSlice1, kMdSlice2, kMdSlice3, kMdAnsiBlue, kMdAnsiMagenta, kMdAnsiCyan, kMdAnsiGreen};
    size_t colour = 0;
    u8 tint = kMdSlice0;  // (a level 1 box's, and stronger that of what is in it)
    for (const TreemapBox& b : boxes) {
        const bool first = b.level == 1;
        DiagramColour fill;
        if (b.change == TreemapBox::kPlain) {
            if (first) tint = kTints[colour++ % std::size(kTints)];
            fill = pal.tone(tint, first ? 0.35f : 0.6f);
        } else if (b.change == TreemapBox::kSame || b.nested) {
            fill = pal.tone(kMdMuted, first ? 0.15f : 0.3f);  // (neither: grey)
        } else {
            fill = pal.tone(b.change == TreemapBox::kGrew ? kMdError : kMdAdded, 0.2f + 0.45f * std::clamp(b.by, 0.f, 1.f));
        }
        RasterPath p;
        p.rect(b.x + 1, b.y + top + 1, std::max(0.f, b.w - 2), std::max(0.f, b.h - 2), 2);
        dr.shape(std::move(p), fill, pal.of(b.change == TreemapBox::kPlain ? kMdBorder : kMdMuted), 1);
        // (Its name and amount where they fit: a box with boxes in it at its top, one with none in its middle.)
        const float fs = size * (first ? 0.95f : 0.8f), room = b.w - 10;
        if (room < fs || b.h < fs * 1.5f) continue;
        if (b.nested || b.h < fs * 3) {  // (one line: "name  amount", the amount left off where it does not fit)
            const float y = b.nested ? b.y + top + fs * 1.15f : b.y + top + b.h / 2 + fs * 0.35f;
            const std::string both = b.name + "  " + b.amount;
            dr.text(text_to_fit(font.width(both, fs, first) <= room ? both : b.name, fs, room, first, font), b.x + 5, y, fs, pal.of(kMdText), font, 0, first);
        } else {
            const float y = b.y + top + b.h / 2 - fs * 0.25f;
            dr.text(text_to_fit(b.name, fs, room, first, font), b.x + 5, y, fs, pal.of(kMdText), font, 0, first);
            dr.text(text_to_fit(b.amount, fs, room, false, font), b.x + 5, y + fs * 1.3f, fs, pal.of(kMdText), font);
        }
    }
    return dr;
}

}  // namespace blit

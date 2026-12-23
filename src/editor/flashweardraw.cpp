#include "flashweardraw.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace blit {

namespace {

constexpr float kWide = 900, kHigh = 640;  // points the sectors are drawn in, about
constexpr float kLegend = 300;
constexpr float kSide = 4096;  // pixels a picture may have on a side
constexpr const char* kLetter[kWearUses] = {"", "D", "M", "S", "L"};

std::string address(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%05llx", static_cast<unsigned long long>(v));
    return b;
}

}  // namespace

size_t flash_wear_columns(size_t sectors) { return sectors <= 32 ? 8 : sectors <= 256 ? 16 : sectors <= 1024 ? 32 : 64; }

RasterPoint flash_wear_middle(const FlashWearAt& at, size_t sector) {
    return {at.x + (static_cast<float>(sector % at.cols) + 0.5f) * at.cell, at.y + (static_cast<float>(sector / at.cols) + 0.5f) * at.cell};
}

size_t flash_wear_hit(const FlashWear& w, const FlashWearAt& at, float x, float y) {
    if (at.cell <= 0 || x < at.x || y < at.y) return kNoSector;
    const size_t col = static_cast<size_t>((x - at.x) / at.cell), row = static_cast<size_t>((y - at.y) / at.cell);
    const size_t n = row * at.cols + col;
    return col < at.cols && n < w.sectors.size() ? n : kNoSector;
}

RasterImage flash_wear_draw(const FlashWear& w, const FlashWearShown& shown, const FlashWearStyle& st, FlashWearAt* place) {
    const DiagramPalette& pal = st.palette;
    const DiagramFont& font = *st.font;
    const WearSummary sum = wear_summary(w);
    FlashWearAt at;
    at.cols = flash_wear_columns(w.sectors.size());
    const size_t rows = (w.sectors.size() + at.cols - 1) / at.cols;
    at.cell = std::clamp(std::min(kWide / static_cast<float>(at.cols), kHigh / static_cast<float>(std::max<size_t>(1, rows))), 9.0f, 64.0f);
    const float grid_w = at.cell * static_cast<float>(at.cols), grid_h = at.cell * static_cast<float>(rows);
    // (A tab shows the whole picture first: words as large as can be read then.)
    const float grow = std::max({1.0f, grid_w / 760, grid_h / 500}), size = st.size * grow, line = size * 1.7f, side = size;
    at.x = side + font.width(address(shown.base + w.sectors.size() * w.sector), size * 0.9f) + size * 0.8f, at.y = size * 3.8f;
    at.w = at.x + grid_w + 2 * side + kLegend * grow, at.h = std::max(at.y + grid_h + side, size * 28);
    at.scale = std::min({st.density, kSide / at.w, kSide / at.h});
    *place = at;
    RasterImage img(static_cast<int>(std::ceil(at.w * at.scale)), static_cast<int>(std::ceil(at.h * at.scale)));
    Drawing dr;
    dr.w = at.w + 1, dr.h = at.h + 1;  // (its ground to the picture's last row and column whole)
    const auto box = [&](float x, float y, float bw, float bh, DiagramColour c, float r = 0) {
        RasterPath p;
        p.rect(x, y, bw, bh, r);
        dr.shape(std::move(p), c);
    };
    box(0, 0, at.w + 1, at.h + 1, pal.tone(kMdText, 0));

    const double full = static_cast<double>(shown.of_life ? shown.rated : std::max<u64>(1, sum.most));
    const auto heat = [&](u64 erases) { return diagram_heat(static_cast<double>(erases) / full, pal.dark()); };
    const auto ink_on = [](DiagramColour c) {
        const bool light = c.r * 0.3f + c.g * 0.59f + c.b * 0.11f > 0.5f;
        return light ? DiagramColour{0.07f, 0.09f, 0.13f, 1} : DiagramColour{1, 1, 1, 1};
    };
    const DiagramColour unknown = pal.tone(kMdText, 0.09f);

    dr.text(shown.name.empty() ? w.layer : shown.name, at.x, size * 1.5f, size * 1.15f, pal.of(kMdText), font, 0, true);
    dr.text(w.layer + " \xC2\xB7 " + std::to_string(w.sectors.size()) + " sectors of " + std::to_string(w.sector) + " bytes", at.x, size * 2.8f, size * 0.92f, pal.of(kMdMuted), font);

    const float gap = at.cell >= 20 ? 1.5f : 0.5f;
    const float letter = std::min(at.cell * 0.42f, size);
    const size_t every = std::max<size_t>(1, static_cast<size_t>(std::ceil(size * 1.3f / at.cell)));
    for (size_t r = 0; r < rows; r += every)
        dr.text(address(shown.base + r * at.cols * w.sector), at.x - size * 0.8f, at.y + (static_cast<float>(r) + 0.5f) * at.cell + size * 0.32f, size * 0.9f, pal.of(kMdMuted), font, 2);
    for (size_t i = 0; i < w.sectors.size(); ++i) {
        const WearSector& s = w.sectors[i];
        const RasterPoint m = flash_wear_middle(at, i);
        const bool known = s.known != WearKnown::kNothing;
        const DiagramColour c = known ? heat(s.erases) : unknown;
        box(m.x - at.cell / 2 + gap, m.y - at.cell / 2 + gap, at.cell - 2 * gap, at.cell - 2 * gap, c, at.cell >= 20 ? 3 : 0);
        if (letter >= 6)
            if (const char* const l = kLetter[static_cast<size_t>(s.use)]; *l) dr.text(l, m.x, m.y + letter * 0.36f, letter, known ? ink_on(c) : pal.of(kMdMuted), font, 1);
    }
    if (shown.sector < w.sectors.size()) {
        const RasterPoint m = flash_wear_middle(at, shown.sector);
        RasterPath r;
        r.rect(m.x - at.cell / 2 - 0.5f, m.y - at.cell / 2 - 0.5f, at.cell + 1, at.cell + 1, 3);
        dr.shape(r, {}, pal.tone(kMdText, 0), 5 * grow);
        dr.shape(std::move(r), {}, pal.of(kMdText), 2 * grow);
    }

    // What the colours and letters mean.
    float x = at.x + grid_w + 2 * side, y = at.y;
    const float right = at.w - side, room = right - x;
    const auto heading = [&](const std::string& s) { dr.text(s, x, y + size, size, pal.of(kMdText), font, 0, true), y += line * 1.1f; };
    const auto words = [&](const std::string& a, const std::string& b) {
        dr.text(a, x, y + size, size, pal.of(b.empty() ? kMdMuted : kMdText), font);
        if (!b.empty()) dr.text(b, right, y + size, size, pal.of(kMdMuted), font, 2);
        y += line;
    };
    heading(shown.of_life ? "Of a sector's rated life" : "Erases, to the most worn");
    constexpr int kSteps = 48;
    for (int i = 0; i < kSteps; ++i) box(x + room * static_cast<float>(i) / kSteps, y + size * 0.2f, room / kSteps + 0.4f, size * 1.1f, diagram_heat((i + 0.5) / kSteps, pal.dark()));
    y += size * 1.6f;
    dr.text("0", x, y + size, size, pal.of(kMdMuted), font);
    dr.text(std::to_string(static_cast<u64>(full)), right, y + size, size, pal.of(kMdMuted), font, 2);
    y += line;
    box(x, y + size * 0.2f, size, size, unknown, 2);
    dr.text("not counted", x + size * 1.6f, y + size, size, pal.of(kMdText), font);
    y += line * 1.6f;

    heading("Used for");
    for (const WearUse u : {WearUse::kMeta, WearUse::kData, WearUse::kSpare, WearUse::kKept, WearUse::kFree}) {
        const size_t n = static_cast<size_t>(u);
        if (!sum.uses[n]) continue;
        dr.text(kLetter[n], x + size * 0.5f, y + size, size, pal.of(kMdMuted), font, 1, true);
        dr.text(wear_use_name(u), x + size * 1.6f, y + size, size, pal.of(kMdText), font);
        dr.text(std::to_string(sum.uses[n]), right, y + size, size, pal.of(kMdMuted), font, 2);
        y += line;
    }
    y += line * 0.6f;

    heading("Wear");
    if (sum.known) {
        words("Most", std::to_string(sum.most) + " \xC2\xB7 " + wear_percent(sum.most, shown.rated));
        words("Mean", std::to_string(static_cast<u64>(std::lround(sum.mean))) + " \xC2\xB7 " + wear_percent(static_cast<u64>(std::lround(sum.mean)), shown.rated));
    }
    if (w.has_total) words("In all, about", std::to_string(w.total));
    if (w.wraps) words("Starts over after", std::to_string(w.wraps));
    words("Rated", std::to_string(shown.rated));
    diagram_paint(dr, at.scale, font, &img);
    return img;
}

}  // namespace blit

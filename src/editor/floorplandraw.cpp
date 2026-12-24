#include "floorplandraw.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace blit {

namespace {

constexpr float kWide = 1180, kHigh = 860;  // points the chip is drawn in, about
constexpr float kLegend = 300;
constexpr float kSide = 4096;  // pixels a picture may have on a side
constexpr float kNearlyFull = 0.9f;

DiagramColour hex(u32 rgb) {
    return {static_cast<float>(rgb >> 16 & 255) / 255, static_cast<float>(rgb >> 8 & 255) / 255, static_cast<float>(rgb & 255) / 255, 1};
}

// Six hues told apart by those who do not see red or green, for a light
// background and a dark one; the modules past them share a grey. (Any two
// may touch on a chip, so the names are on it too, and one can be lit alone.)
constexpr u32 kLight[kFloorplanColours] = {0x257de0, 0xf47230, 0x00b894, 0x6a4ce2, 0xee7fac, 0x008a17};
constexpr u32 kDark[kFloorplanColours] = {0x338ced, 0xe76624, 0x00a888, 0x9887ef, 0xe24d8b, 0x0aac23};
constexpr u32 kFull = 0xdc3c3d;  // nearly full: said in the legend

// How full, as one hue from near the background to far from it.
DiagramColour heat(double k, const DiagramPalette& pal) {
    if (k >= kNearlyFull) return hex(kFull);
    return diagram_heat(k / static_cast<double>(kNearlyFull), pal.dark());
}

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
};

Box tile_box(const Floorplan& p, const FloorplanAt& at, u32 t) {
    const u32 y = p.tile_y(t);
    const float tall = p.tiles[t].tall;
    // (A tall one goes up the screen from its own row.)
    const float row = static_cast<float>(p.y_up ? p.h - 1 - y : y);
    return {at.x + static_cast<float>(p.tile_x(t)) * at.tile, at.y + (row - tall + 1) * at.tile, at.tile, at.tile * tall};
}

// The places of a tile: columns and rows of them, as square as they come out.
void slots_of(u32 n, float w, float h, u32* cols, u32* rows) {
    *cols = std::max(1u, static_cast<u32>(std::lround(std::sqrt(static_cast<float>(n) * w / h))));
    while (*cols > 1 && n % *cols) --*cols;
    *rows = (n + *cols - 1) / *cols;
}

Box cell_box(const Floorplan& p, const FloorplanAt& at, u32 cell) {
    const FpCell& c = p.cells[cell];
    if (c.w > 0) {  // (its own place and size)
        const float up = static_cast<float>(p.h) - c.y - c.h;
        return {at.x + c.x * at.tile, at.y + (p.y_up ? up : c.y) * at.tile, c.w * at.tile, c.h * at.tile};
    }
    const Box b = tile_box(p, at, c.tile);
    const float gap = b.w * 0.08f;
    u32 cols = 1, rows = 1;
    slots_of(p.slots[static_cast<size_t>(p.tiles[c.tile].kind)], b.w, b.h, &cols, &rows);
    const float w = (b.w - 2 * gap) / static_cast<float>(cols), h = (b.h - 2 * gap) / static_cast<float>(rows);
    return {b.x + gap + static_cast<float>(c.slot % cols) * w, b.y + b.h - gap - static_cast<float>(c.slot / cols + 1) * h, w, h};
}

// Boxes straight into the pixels, opaque: a chip has a hundred thousand.
void fill(RasterImage& img, float scale, Box b, DiagramColour c, float inset = 0) {
    const int x0 = std::max(0, static_cast<int>(std::lround((b.x + inset) * scale))), y0 = std::max(0, static_cast<int>(std::lround((b.y + inset) * scale)));
    const int x1 = std::min(img.w(), std::max(x0 + 1, static_cast<int>(std::lround((b.x + b.w - inset) * scale)))),
              y1 = std::min(img.h(), std::max(y0 + 1, static_cast<int>(std::lround((b.y + b.h - inset) * scale))));
    const u8 px[4] = {static_cast<u8>(std::lround(c.r * 255)), static_cast<u8>(std::lround(c.g * 255)), static_cast<u8>(std::lround(c.b * 255)), 255};
    u8* const at = img.pixels().data();
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) std::copy(px, px + 4, at + (static_cast<size_t>(y) * static_cast<size_t>(img.w()) + static_cast<size_t>(x)) * 4);
}

std::string percent(double k) {
    const int n = static_cast<int>(std::lround(k * 100));
    return n == 0 && k > 0 ? "<1%" : std::to_string(n) + "%";
}

std::string fit(const DiagramFont& font, std::string s, float size, float room, bool bold = false) {
    if (font.width(s, size, bold) <= room) return s;
    while (!s.empty()) {
        do s.pop_back();
        while (!s.empty() && (static_cast<u8>(s.back()) & 0xC0) == 0x80);
        if (font.width(s + "\xE2\x80\xA6", size, bold) <= room) break;
    }
    return s + "\xE2\x80\xA6";
}

std::string name_of(const Floorplan& p, u32 module) {
    if (module) return p.modules[module].path;
    return p.design.empty() ? "the top's own" : p.design + "'s own";
}

}  // namespace

DiagramColour floorplan_colour(size_t nth, bool dark) {
    if (nth >= kFloorplanColours) return hex(dark ? 0x7d7d7d : 0x9a9a9a);
    return hex(dark ? kDark[nth] : kLight[nth]);
}

RasterPoint floorplan_middle(const Floorplan& p, const FloorplanAt& at, u32 tile, u32 cell) {
    const Box b = cell != kFpNone ? cell_box(p, at, cell) : tile_box(p, at, tile);
    return {b.x + b.w / 2, b.y + b.h / 2};
}

u32 floorplan_hit(const Floorplan& p, const FloorplanAt& at, float x, float y, u32* cell) {
    *cell = kFpNone;
    if (at.tile <= 0 || x < at.x || y < at.y) return kFpNone;
    const u32 col = static_cast<u32>((x - at.x) / at.tile), row = static_cast<u32>((y - at.y) / at.tile);
    if (col >= p.w || row >= p.h) return kFpNone;
    u32 t = p.at(col, p.y_up ? p.h - 1 - row : row);
    if (p.tiles[t].owner != kFpNone) t = p.tiles[t].owner;
    float best = 0;
    for (const u32 c : p.tiles[t].cells) {  // (the cell nearest: a press need not be on one)
        const RasterPoint m = floorplan_middle(p, at, t, c);
        const float d = (m.x - x) * (m.x - x) + (m.y - y) * (m.y - y);
        if (*cell == kFpNone || d < best) *cell = c, best = d;
    }
    return t;
}

RasterImage floorplan_draw(const Floorplan& p, const FloorplanShown& shown, const FloorplanStyle& st, FloorplanAt* place) {
    const DiagramPalette& pal = st.palette;
    const DiagramFont& font = *st.font;
    const bool dark = pal.dark(), modules = shown.show == FpShow::kModules;
    FloorplanAt at;
    at.tile = std::clamp(std::min(kWide / static_cast<float>(p.w), kHigh / static_cast<float>(p.h)), 6.0f, 48.0f);
    const float chip_w = at.tile * static_cast<float>(p.w), chip_h = at.tile * static_cast<float>(p.h);
    // (A tab shows the whole picture first: words and lines as large as can be read then.)
    const float grow = std::max({1.0f, chip_w / 760, chip_h / 500}), size = st.size * grow, line = size * 1.7f, side = size;
    at.x = side, at.y = size * 3.6f;
    at.w = at.x + chip_w + 2 * side + kLegend * grow, at.h = std::max(at.y + chip_h + side, size * 30);
    at.scale = std::min({st.density, kSide / at.w, kSide / at.h});
    *place = at;
    RasterImage img(static_cast<int>(std::ceil(at.w * at.scale)), static_cast<int>(std::ceil(at.h * at.scale)));
    const DiagramColour ground = pal.tone(kMdText, 0);
    fill(img, at.scale, {0, 0, at.w, at.h}, ground);

    // The tiles.
    const float inset = at.tile >= 10 ? 0.5f : 0;
    auto tile_colour = [&](FpKind k) {
        switch (k) {
            case FpKind::kNone: return ground;
            case FpKind::kRam:
            case FpKind::kMacro: return pal.tone(kMdText, 0.17f);
            case FpKind::kDsp: return pal.tone(kMdText, 0.24f);
            case FpKind::kRouting: return pal.tone(kMdText, 0.035f);
            default: return pal.tone(kMdText, k == FpKind::kLogic ? 0.07f : 0.11f);
        }
    };
    for (u32 t = 0; t < p.tiles.size(); ++t) {
        if (p.tiles[t].kind == FpKind::kNone) continue;
        fill(img, at.scale, tile_box(p, at, t), tile_colour(p.tiles[t].kind), inset);
    }
    if (!modules)  // (each row of a tall one its own)
        for (u32 t = 0; t < p.tiles.size(); ++t) {
            const FpTile& of = p.tiles[t];
            if (of.kind == FpKind::kNone && of.owner == kFpNone) continue;
            const float row = static_cast<float>(p.y_up ? p.h - 1 - p.tile_y(t) : p.tile_y(t));
            // (a tall tile's other rows have routing beside them of their own)
            double k = floorplan_full(p, t, shown.show);
            if (of.owner != kFpNone && !of.across && !of.up) {
                for (u32 d = 1; d <= 3; ++d)
                    if (const u32 n = t + d; p.tile_x(t) + d < p.w && p.tiles[n].kind == FpKind::kRouting) {
                        k = floorplan_full(p, n, shown.show);
                        break;
                    }
            }
            if (k > 0) fill(img, at.scale, {at.x + static_cast<float>(p.tile_x(t)) * at.tile, at.y + row * at.tile, at.tile, at.tile}, heat(k, pal), inset);
        }

    // The cells, by module.
    const std::vector<FpGroup> groups = floorplan_groups(p, shown.depth);
    std::map<u32, size_t> nth;
    for (size_t i = 0; i < groups.size(); ++i) nth[groups[i].module] = i;
    auto is_lit = [&](u32 module) {
        if (shown.lit == kFpNone) return true;
        for (u32 m = module;; m = p.modules[m].parent) {
            if (m == shown.lit) return true;
            if (!m) return false;
        }
    };
    struct Spot {
        double x = 0, y = 0;
        u32 n = 0;
    };
    std::vector<Spot> spots(groups.size());
    if (modules)
        for (u32 c = 0; c < p.cells.size(); ++c) {
            if (p.cells[c].port) {
                fill(img, at.scale, cell_box(p, at, c), pal.tone(kMdText, 0.6f));
                continue;
            }
            const size_t g = nth[floorplan_group_of(p, p.cells[c].module, shown.depth)];
            const bool lit = is_lit(p.cells[c].module);
            const Box b = cell_box(p, at, c);
            fill(img, at.scale, b, lit ? floorplan_colour(g, dark) : pal.tone(kMdText, 0.3f), std::min(b.w, b.h) * at.scale >= 5 ? 0.5f : 0);
            if (lit) spots[g].x += static_cast<double>(b.x + b.w / 2), spots[g].y += static_cast<double>(b.y + b.h / 2), ++spots[g].n;
        }

    Drawing dr;
    dr.w = at.w, dr.h = at.h;
    // Heading.
    const u32 cells = floorplan_cells(p);
    std::string about = std::to_string(cells) + (cells == 1 ? " cell" : " cells") + (p.tool.empty() ? "" : " \xC2\xB7 placed by " + p.tool);
    if (p.unplaced) about += ", " + std::to_string(p.unplaced) + " not placed yet";
    const std::string head = (p.design.empty() ? std::string() : p.design + " on ") + (p.device.empty() ? std::string("a chip not named") : p.device);
    dr.text(head, at.x, size * 1.5f, size * 1.15f, pal.of(kMdText), font, 0, true);
    static constexpr const char* kShows[] = {"cells by module", "routing congestion", "routing congestion, across", "routing congestion, up and down"};
    dr.text(std::string(kShows[static_cast<size_t>(shown.show)]) + " \xC2\xB7 " + about, at.x, size * 2.8f, size * 0.92f, pal.of(kMdMuted), font);

    // A module's name in the middle of its cells, where it has a good many (in the text's ink, on the background's).
    auto on_ground = [&](const std::string& s, float x, float y, float fs, bool bold) {
        const float w = font.width(s, fs, bold);
        RasterPath r;
        r.rect(x - w / 2 - fs * 0.4f, y - fs * 0.75f, w + fs * 0.8f, fs * 1.5f, fs * 0.35f);
        DiagramColour under = ground;
        under.a = 0.86f;
        dr.shape(std::move(r), under);
        dr.text(s, x, y + fs * 0.35f, fs, pal.of(kMdText), font, 1, bold);
    };
    if (modules && shown.path.empty()) {
        std::vector<Box> put;
        for (size_t g = 0; g < groups.size() && g < kFloorplanColours; ++g) {
            if (!spots[g].n || groups[g].cells * 50 < cells) continue;
            std::string name = name_of(p, groups[g].module);
            name = name.substr(name.rfind('.') + 1);
            const float x = static_cast<float>(spots[g].x / spots[g].n), y = static_cast<float>(spots[g].y / spots[g].n), w = font.width(name, size) + size;
            const Box b{x - w / 2, y - size * 0.8f, w, size * 1.6f};
            if (std::ranges::any_of(put, [&](const Box& o) { return b.x < o.x + o.w && o.x < b.x + b.w && b.y < o.y + o.h && o.y < b.y + b.h; })) continue;
            put.push_back(b);
            on_ground(name, x, y, size, false);
        }
    }

    // The path: through its cells, in the text's ink with the background round it, its ends marked.
    if (!shown.path.empty()) {
        RasterPath way;
        for (size_t i = 0; i < shown.path.size(); ++i) {
            const RasterPoint m = floorplan_middle(p, at, p.cells[shown.path[i]].tile, shown.path[i]);
            i ? way.line_to(m.x, m.y) : way.move_to(m.x, m.y);
        }
        dr.shape(way, {}, ground, 6 * grow, {}, RasterStroke::kRound);
        dr.shape(way, {}, pal.of(kMdText), 2 * grow, {}, RasterStroke::kRound);
        for (size_t i = 0; i < shown.path.size(); ++i) {
            const RasterPoint m = floorplan_middle(p, at, p.cells[shown.path[i]].tile, shown.path[i]);
            const bool first = i == 0, last = i + 1 == shown.path.size();
            const float r = (first || last ? 6 : 3.5f) * grow;
            RasterPath dot;
            dot.ellipse(m.x, m.y, r, r);
            dr.shape(std::move(dot), first ? ground : pal.of(kMdText), first ? pal.of(kMdText) : ground, (first ? 2.5f : 1.5f) * grow);
        }
    }

    // What is chosen: its tile, and the cell in it.
    if (shown.tile != kFpNone && shown.tile < p.tiles.size()) {
        const Box b = tile_box(p, at, shown.tile);
        RasterPath r;
        r.rect(b.x - 1.5f, b.y - 1.5f, b.w + 3, b.h + 3, 2);
        dr.shape(r, {}, ground, 5 * grow);
        dr.shape(std::move(r), {}, pal.of(kMdText), 2 * grow);
        if (modules && shown.cell != kFpNone) {
            const Box c = cell_box(p, at, shown.cell);
            RasterPath q;
            q.rect(c.x - 0.5f, c.y - 0.5f, c.w + 1, c.h + 1);
            dr.shape(std::move(q), {}, pal.of(kMdText), 1.5f);
        }
    }

    // What the colours mean.
    float x = at.x + chip_w + 2 * side, y = at.y;
    const float right = at.w - side, room = right - x;
    auto heading = [&](const std::string& s) { dr.text(s, x, y + size, size, pal.of(kMdText), font, 0, true), y += line * 1.1f; };
    auto row = [&](DiagramColour c, const std::string& name, const std::string& value, bool lit = false) {
        RasterPath q;
        q.rect(x, y + size * 0.2f, size, size, 2);
        dr.shape(std::move(q), c);
        const float vw = value.empty() ? 0 : font.width(value, size) + size * 0.6f;
        dr.text(fit(font, name, size, room - size * 1.6f - vw, lit), x + size * 1.6f, y + size, size, pal.of(kMdText), font, 0, lit);
        if (!value.empty()) dr.text(value, right, y + size, size, pal.of(kMdMuted), font, 2);
        y += line;
    };
    if (modules) {
        heading("Modules, by their cells");
        u32 rest = 0, rest_cells = 0;
        const double all = static_cast<double>(std::max(1u, cells));
        for (size_t g = 0; g < groups.size(); ++g) {
            if (g >= kFloorplanColours && groups.size() > kFloorplanColours + 1) {
                ++rest, rest_cells += groups[g].cells;
                continue;
            }
            row(floorplan_colour(g, dark), name_of(p, groups[g].module), std::to_string(groups[g].cells) + " \xC2\xB7 " + percent(groups[g].cells / all), groups[g].module == shown.lit);
        }
        if (rest) row(floorplan_colour(kFloorplanColours, dark), std::to_string(rest) + " others", std::to_string(rest_cells) + " \xC2\xB7 " + percent(rest_cells / all));
        y += line * 0.6f;
    } else {
        heading("How full a tile's routing is");
        const float bar = room, high = size * 1.1f;
        const int steps = 60;
        for (int i = 0; i < steps; ++i)
            fill(img, at.scale, {x + bar * static_cast<float>(i) / steps, y + size * 0.2f, bar / steps, high}, heat((i + 0.5) / steps, pal));
        y += high + size * 0.5f;
        dr.text("0%", x, y + size, size, pal.of(kMdMuted), font);
        dr.text("50%", x + bar / 2, y + size, size, pal.of(kMdMuted), font, 1);
        dr.text("100%", right, y + size, size, pal.of(kMdMuted), font, 2);
        y += line;
        row(hex(kFull), "90% or more: nearly full", "");
        // (Against what: said, as it is not the same.)
        dr.text(p.most_known ? p.own_routing ? "of the tracks through a tile, at most:" : "of the wires a tile starts:" : "of the most any tile has taken:", x, y + size, size, pal.of(kMdMuted), font);
        y += line;
        dr.text(std::to_string(p.most_across) + " across, " + std::to_string(p.most_up) + " up and down", x, y + size, size, pal.of(kMdMuted), font);
        y += line * 1.6f;
        if (p.planned) {
            dr.text("As the global router plans it", x, y + size, size, pal.of(kMdMuted), font);
            y += line * 1.6f;
        }
        if (!p.routed) {
            dr.text("Not routed yet", x, y + size, size, pal.of(kMdText), font);
            y += line;
        } else {
            heading("Fullest");
            for (const u32 t : floorplan_fullest(p, shown.show, 5)) {
                const std::string name = p.tiles[t].name.empty() ? "X" + std::to_string(p.tile_x(t)) + "/Y" + std::to_string(p.tile_y(t)) : p.tiles[t].name;
                row(heat(floorplan_full(p, t, shown.show), pal), name, percent(floorplan_full(p, t, shown.show)));
            }
        }
        y += line * 0.6f;
    }
    if (modules) {
        heading("The chip");
        for (const FpKind k : {FpKind::kLogic, FpKind::kRam, FpKind::kDsp, FpKind::kIo, FpKind::kMacro}) {
            u32 have = 0, used = 0;
            for (const FpTile& t : p.tiles)
                if (t.kind == k) ++have, used += !t.cells.empty();
            if (have) row(tile_colour(k), std::string(floorplan_kind(k)), std::to_string(used) + " of " + std::to_string(have) + " tiles");
        }
        y += line * 0.6f;
    }
    if (!shown.path.empty()) {
        heading("Timing path");
        dr.text(fit(font, shown.path_name, size, room), x, y + size, size, pal.of(kMdText), font);
        y += line;
        dr.text("from the ring to the dot, " + std::to_string(shown.path.size()) + " cells", x, y + size, size, pal.of(kMdMuted), font);
    }
    diagram_paint(dr, at.scale, font, &img);
    return img;
}

}  // namespace blit

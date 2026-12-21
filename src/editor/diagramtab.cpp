#include "diagramtab.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace blit {

namespace {

// Every shape and line of text moved by (dx, dy).
void shift(Drawing* d, float dx, float dy) {
    for (DiagramItem& it : d->items) {
        if (it.kind == DiagramItem::kText) {
            it.x += dx, it.y += dy;
            continue;
        }
        for (size_t i = 0; i + 1 < it.path.pts.size(); i += 2) it.path.pts[i] += dx, it.path.pts[i + 1] += dy;
    }
}

// The kinds a node can be lit in: those with style lines.
bool styled(std::string_view source) {
    for (const std::string& s : diagram_statements(source, true)) {
        const std::string first = diagram_lower(diagram_trim(s));
        return first.starts_with("graph") || first.starts_with("flowchart") || first.starts_with("statediagram");
    }
    return false;
}

}  // namespace

void diagram_opaque(RasterImage& img, const DiagramPalette& pal) {
    std::vector<u8>& px = img.pixels();
    const float bg[3] = {pal.bg[0] * 255, pal.bg[1] * 255, pal.bg[2] * 255};
    for (size_t k = 0; k + 3 < px.size(); k += 4) {
        const float a = px[k + 3] / 255.f;
        for (int c = 0; c < 3; ++c) px[k + static_cast<size_t>(c)] = static_cast<u8>(std::min(255.f, px[k + static_cast<size_t>(c)] + bg[c] * (1 - a)));
        px[k + 3] = 255;
    }
}

std::string diagram_hex(DiagramColour c) {
    auto byte = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    char b[16];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", byte(c.r), byte(c.g), byte(c.b));
    return b;
}

std::string diagram_lit(std::string_view source, const std::string& id, const std::string& fill, const std::string& stroke) {
    std::string s(source);
    if (id.empty() || !styled(source)) return s;
    if (!s.empty() && s.back() != '\n') s += '\n';
    return s + "    style " + id + " fill:" + fill + ",stroke:" + stroke + ",stroke-width:3px\n";
}

bool diagram_tab_draw(const DiagramPage& page, size_t part, int chosen, const DiagramStyle& st, Drawing* out, std::vector<DiagramPlaced>* placed, std::string* err,
                      DiagramGeometry* geo_out) {
    *out = {};
    if (placed) placed->clear();
    const DiagramFont& font = *st.font;
    const float size = st.size, margin = size * 1.5f;
    const DiagramPart* p = part < page.diagrams.size() ? &page.diagrams[part] : nullptr;

    // The diagram first (its width says how wide the words above it may be).
    Drawing chart;
    DiagramGeometry geo;
    std::string why;
    bool drawn = false;
    if (!p) {
        why = "No diagram";
    } else if (p->source.empty()) {
        why = p->why.empty() ? std::string("Nothing to draw") : p->why;
    } else {
        std::string source = p->source;
        if (chosen >= 0 && static_cast<size_t>(chosen) < page.nodes.size() && page.nodes[static_cast<size_t>(chosen)].diagram == part)
            source = diagram_lit(source, page.nodes[static_cast<size_t>(chosen)].id, diagram_hex(st.palette.tone(kMdAccent, 0.3f)), diagram_hex(st.palette.of(kMdAccent)));
        std::string e;
        const u8 made = diagram_make(source, st, &chart, &e, &geo);
        if (made == kDiagramDrawn) drawn = true;
        if (geo_out) *geo_out = geo;
        else why = made == kDiagramError ? "The diagram has a mistake: " + e : e.empty() ? std::string("Not a kind of diagram blit draws") : e;
    }

    // Above it: the heading, the line on what it shows, the part's name.
    const float room = std::max(drawn ? chart.w : 0.0f, size * 40);
    float y = margin;
    float wide = 0;
    auto line = [&](const std::string& text, float at, u8 ink, bool bold) {
        out->text(text, margin, y + font.ascent(at), at, st.palette.of(ink), font, 0, bold);
        wide = std::max(wide, font.width(text, at, bold));
        y += font.line(at);
    };
    auto para = [&](const std::string& text, float at, u8 ink, bool bold) {
        if (text.empty()) return;
        std::vector<std::string> lines;
        for (size_t from = 0; from <= text.size();) {
            const size_t nl = std::min(text.find('\n', from), text.size());
            lines.push_back(text.substr(from, nl - from));
            from = nl + 1;
        }
        for (const std::string& l : diagram_wrap(lines, room, at, font)) line(l, at, ink, bold);
        y += at * 0.5f;
    };
    para(page.heading, size * 1.4f, kMdHeading1, true);
    para(page.about, size, kMdMuted, false);
    if (p && page.diagrams.size() > 1)
        para(p->name + "  (" + std::to_string(part + 1) + " of " + std::to_string(page.diagrams.size()) + ")", size * 1.15f, kMdHeading2, true);
    if (p) para(p->about, size, kMdText, false);
    if (y > margin) y += size * 0.5f;

    if (!drawn) {
        para(why, size, p && p->source.empty() ? kMdMuted : kMdError, false);
        out->w = std::max(wide, size * 10) + 2 * margin, out->h = y + margin;
        if (err) *err = why;
        return false;
    }
    shift(&chart, margin, y);
    for (DiagramItem& it : chart.items) out->items.push_back(std::move(it));
    out->w = std::max(wide, chart.w) + 2 * margin, out->h = y + chart.h + margin;

    if (placed) {
        for (size_t k = 0; k < page.nodes.size(); ++k) {
            const DiagramNode& n = page.nodes[k];
            if (n.diagram != part) continue;
            for (const DiagramGeometry::Box& b : geo.boxes)
                if (b.kind == "node" && b.name == n.id) {
                    placed->push_back({static_cast<int>(k), b.x + margin, b.y + y, b.w, b.h});
                    break;
                }
        }
        std::ranges::stable_sort(*placed, [](const DiagramPlaced& a, const DiagramPlaced& b) {
            const float ay = std::round(a.y), by = std::round(b.y);
            return ay != by ? ay < by : a.x < b.x;
        });
    }
    return true;
}

int diagram_tab_step(const std::vector<DiagramPlaced>& placed, int chosen, int by) {
    if (placed.empty()) return -1;
    const int n = static_cast<int>(placed.size());
    int at = -1;
    for (int k = 0; k < n; ++k)
        if (placed[static_cast<size_t>(k)].node == chosen) at = k;
    if (at < 0) return placed[by >= 0 ? 0 : static_cast<size_t>(n - 1)].node;
    return placed[static_cast<size_t>(((at + by) % n + n) % n)].node;
}

int diagram_tab_at(const std::vector<DiagramPlaced>& placed, float x, float y) {
    for (const DiagramPlaced& p : placed)
        if (x >= p.x && x <= p.x + p.w && y >= p.y && y <= p.y + p.h) return p.node;
    return -1;
}

}  // namespace blit

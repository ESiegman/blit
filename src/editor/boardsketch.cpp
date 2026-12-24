#include "boardsketch.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace blit {

namespace {

constexpr float kWide = 1180, kHigh = 800;  // points a drawing is fitted in, about
constexpr float kSide = 4096;               // pixels a picture may have on a side
constexpr float kLeastText = 4.5f;          // points: smaller words are not drawn
constexpr float kTurn = 6.28318530718f;

struct Bounds {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    bool any() const { return x0 <= x1; }
    void add(RasterPoint p, float r = 0) {
        x0 = std::min(x0, p.x - r), y0 = std::min(y0, p.y - r);
        x1 = std::max(x1, p.x + r), y1 = std::max(y1, p.y + r);
    }
    void add(const SketchShape& s) {
        for (const RasterPoint& p : s.pts) add(p, s.width / 2);
        if (s.text.empty() || s.pts.empty()) return;
        // (About as wide as it will be: which way it runs is by its angle and side.)
        const float len = s.size * 0.62f * static_cast<float>(s.text.size()), from = s.align == 0 ? 0 : s.align == 1 ? -len / 2 : -len;
        const float a = s.angle * kTurn / 360, dx = std::cos(a), dy = -std::sin(a);
        add({s.pts[0].x + dx * from, s.pts[0].y + dy * from}, s.size / 2);
        add({s.pts[0].x + dx * (from + len), s.pts[0].y + dy * (from + len)}, s.size / 2);
    }
    float area() const { return (x1 - x0) * (y1 - y0); }
    bool holds(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
};

DiagramColour hex(u32 rgb) {
    return {static_cast<float>(rgb >> 16 & 255) / 255, static_cast<float>(rgb >> 8 & 255) / 255, static_cast<float>(rgb & 255) / 255, 1};
}

// The copper's layers as board tools colour them (the front red, the back
// blue), told apart by their lightness too; the rest from the theme.
DiagramColour ink_of(SketchInk k, const DiagramPalette& pal) {
    const bool dark = pal.dark();
    switch (k) {
        case SketchInk::kZone: return pal.tone(kMdText, 0.10f);
        case SketchInk::kBack: return hex(dark ? 0x4d7fc4 : 0x2f62ad);
        case SketchInk::kInner: return hex(dark ? 0x7fae5a : 0x4d8a2a);
        case SketchInk::kFront: return hex(dark ? 0xd0564f : 0xc43c35);
        case SketchInk::kVia: return pal.tone(kMdText, 0.62f);
        case SketchInk::kHole: return pal.tone(kMdText, 0);
        case SketchInk::kSilk: return pal.tone(kMdText, 0.5f);
        case SketchInk::kEdge: return pal.tone(kMdText, 0.8f);
        case SketchInk::kSheet: return pal.tone(kMdText, 0.45f);
        case SketchInk::kBody: return pal.tone(kMdText, 0.7f);
        case SketchInk::kPin: return pal.tone(kMdText, 0.55f);
        case SketchInk::kWire: return hex(dark ? 0x4fae7b : 0x1f8a52);
        case SketchInk::kLabel: return pal.tone(kMdText, 0.8f);
    }
    return pal.of(kMdText);
}

DiagramColour towards(DiagramColour a, DiagramColour b, float k) { return {a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, 1}; }

float to_segment(float x, float y, RasterPoint a, RasterPoint b) {
    const float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
    const float t = len > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / len, 0.0f, 1.0f) : 0;
    return std::hypot(x - a.x - t * dx, y - a.y - t * dy);
}

bool inside(const std::vector<RasterPoint>& p, float x, float y) {
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if ((p[i].y > y) != (p[j].y > y) && x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

// How far a point is from a shape (0: on it).
float away(const SketchShape& s, float x, float y) {
    if (s.pts.empty()) return 1e9f;
    if (s.area && s.pts.size() > 2 && inside(s.pts, x, y)) return 0;
    float best = 1e9f;
    if (s.pts.size() == 1) best = std::hypot(x - s.pts[0].x, y - s.pts[0].y);
    for (size_t i = 0; i + 1 < s.pts.size(); ++i) best = std::min(best, to_segment(x, y, s.pts[i], s.pts[i + 1]));
    return std::max(0.0f, best - s.width / 2);
}

bool is_pick_part(const BoardSketch& s, const SketchShape& sh, const BoardPick& p) { return sh.part >= 0 && !p.part.empty() && s.parts[static_cast<size_t>(sh.part)] == p.part; }

std::vector<Bounds> part_bounds(const BoardSketch& s) {
    std::vector<Bounds> out(s.parts.size());
    for (const SketchShape& sh : s.shapes)
        if (sh.part >= 0 && sh.text.empty()) out[static_cast<size_t>(sh.part)].add(sh);
    return out;
}

// The shapes that are what is chosen: with a net, its own; else the part's.
Bounds lit_bounds(const BoardSketch& s, const SketchShown& shown, const std::vector<bool>& nets) {
    Bounds b;
    for (const SketchShape& sh : s.shapes)
        if (sh.ink != SketchInk::kZone && ((sh.net >= 0 && nets[static_cast<size_t>(sh.net)]) || is_pick_part(s, sh, shown.pick))) b.add(sh);
    return b;
}

}  // namespace

void sketch_arc(std::vector<RasterPoint>* out, RasterPoint a, RasterPoint m, RasterPoint b) {
    const double ax = static_cast<double>(a.x), ay = static_cast<double>(a.y), mx = static_cast<double>(m.x), my = static_cast<double>(m.y), bx = static_cast<double>(b.x), by = static_cast<double>(b.y);
    const double d = 2 * (ax * (my - by) + mx * (by - ay) + bx * (ay - my));
    out->push_back(a);
    if (std::abs(d) > 1e-9) {
        const double cx = ((ax * ax + ay * ay) * (my - by) + (mx * mx + my * my) * (by - ay) + (bx * bx + by * by) * (ay - my)) / d;
        const double cy = ((ax * ax + ay * ay) * (bx - mx) + (mx * mx + my * my) * (ax - bx) + (bx * bx + by * by) * (mx - ax)) / d;
        const double r = std::hypot(ax - cx, ay - cy), turn = static_cast<double>(kTurn);
        const double from = std::atan2(ay - cy, ax - cx);
        auto on = [&](double v) {  // (from `from`, the way that passes m)
            v -= from;
            while (v < 0) v += turn;
            return v;
        };
        double via = on(std::atan2(my - cy, mx - cx)), to = on(std::atan2(by - cy, bx - cx));
        if (via > to) to -= turn;
        const int n = std::clamp(static_cast<int>(std::abs(to) / 0.2), 2, 64);
        for (int i = 1; i < n; ++i) {
            const double t = from + to * i / n;
            out->push_back({static_cast<float>(cx + r * std::cos(t)), static_cast<float>(cy + r * std::sin(t))});
        }
    }
    out->push_back(b);
}

std::vector<RasterPoint> sketch_circle(RasterPoint c, float r) {
    std::vector<RasterPoint> out;
    constexpr int kPoints = 28;
    for (int i = 0; i <= kPoints; ++i) {
        const float t = kTurn * static_cast<float>(i % kPoints) / kPoints;
        out.push_back({c.x + r * std::cos(t), c.y + r * std::sin(t)});
    }
    return out;
}

void sketch_bounds(BoardSketch* s) {
    Bounds b;
    for (const SketchShape& sh : s->shapes) b.add(sh);
    if (!b.any()) b = {0, 0, 1, 1};
    s->x0 = b.x0, s->y0 = b.y0, s->x1 = b.x1, s->y1 = b.y1;
}

std::vector<bool> sketch_lit(const BoardSketch& s, const SketchShown& shown) {
    std::vector<bool> out(s.nets.size());
    const std::set<SketchPin> pins(shown.pins.begin(), shown.pins.end());
    for (size_t i = 0; i < s.nets.size(); ++i) {
        const SketchNet& n = s.nets[i];
        out[i] = (!shown.pick.net.empty() && n.name == shown.pick.net) || std::ranges::any_of(n.pins, [&](const SketchPin& p) { return pins.contains(p); });
    }
    return out;
}

bool sketch_has(const BoardSketch& s, const SketchShown& shown) {
    return lit_bounds(s, shown, sketch_lit(s, shown)).any();
}

RasterImage sketch_draw(const BoardSketch& s, const SketchShown& shown, const SketchStyle& st, SketchAt* place) {
    const DiagramPalette& pal = st.palette;
    const DiagramFont& font = *st.font;
    const std::vector<bool> nets = sketch_lit(s, shown);
    Bounds view{s.x0, s.y0, s.x1, s.y1};
    const Bounds lit_at = lit_bounds(s, shown, nets);
    const bool any = lit_at.any();
    if (shown.around && any) {
        const float room = std::max({2.0f, (lit_at.x1 - lit_at.x0) * 0.15f, (lit_at.y1 - lit_at.y0) * 0.15f});
        view = {lit_at.x0 - room, lit_at.y0 - room, lit_at.x1 + room, lit_at.y1 + room};
    }
    const float side = st.size, top = st.size * 4.6f, wide = std::max(1e-3f, view.x1 - view.x0), high = std::max(1e-3f, view.y1 - view.y0);
    SketchAt at;
    at.mm = std::min(kWide / wide, kHigh / high);
    at.dx = side - view.x0 * at.mm, at.dy = top - view.y0 * at.mm;
    at.w = std::max(wide * at.mm, st.size * 40) + 2 * side, at.h = high * at.mm + top + side;
    at.scale = std::min({st.density, kSide / at.w, kSide / at.h});
    *place = at;
    RasterImage img(static_cast<int>(std::ceil(at.w * at.scale)), static_cast<int>(std::ceil(at.h * at.scale)));
    const DiagramColour ground = pal.tone(kMdText, 0), accent = hex(pal.dark() ? 0xffc24d : 0xb86a00);
    const float unit = at.scale;
    Drawing dr;
    dr.w = at.w, dr.h = at.h;
    RasterPath whole;
    whole.rect(0, 0, at.w, at.h);
    dr.shape(std::move(whole), ground);

    auto px = [&](RasterPoint p) { return RasterPoint{at.dx + p.x * at.mm, at.dy + p.y * at.mm}; };
    auto trace = [&](RasterPath* path, const SketchShape& sh) {
        // (Areas all wound one way, so that two that overlap in one path stay filled.)
        float turned = 0;
        for (size_t i = 0; sh.area && i < sh.pts.size(); ++i) {
            const RasterPoint &a = sh.pts[i], &b = sh.pts[(i + 1) % sh.pts.size()];
            turned += a.x * b.y - b.x * a.y;
        }
        for (size_t i = 0; i < sh.pts.size(); ++i) {
            const RasterPoint p = px(sh.pts[turned < 0 ? sh.pts.size() - 1 - i : i]);
            if (i == 0) path->move_to(p.x, p.y);
            else path->line_to(p.x, p.y);
        }
        if (sh.area) path->close();
    };
    auto words = [&](const SketchShape& sh, DiagramColour c, bool bold) {
        const float size = sh.size * at.mm * 1.25f;  // (an em is more than a capital's height)
        if (size < kLeastText) return;
        const float w = font.width(sh.text, size, bold), a = sh.angle * kTurn / 360, cs = std::cos(a), sn = std::sin(a);
        RasterPath p;
        font.outline(sh.text, sh.align == 0 ? 0 : sh.align == 1 ? -w / 2 : -w, size * 0.35f, size, bold, &p);
        const RasterPoint o = px(sh.pts[0]);
        for (size_t i = 0; i + 1 < p.pts.size(); i += 2) {
            const float x = p.pts[i], y = p.pts[i + 1];
            p.pts[i] = o.x + x * cs + y * sn, p.pts[i + 1] = o.y - x * sn + y * cs;
        }
        dr.shape(std::move(p), c);
    };
    auto lit = [&](const SketchShape& sh) { return (sh.net >= 0 && nets[static_cast<size_t>(sh.net)]) || is_pick_part(s, sh, shown.pick); };
    auto in_view = [&](const SketchShape& sh) {
        Bounds b;
        b.add(sh);
        return b.x1 >= view.x0 && b.x0 <= view.x1 && b.y1 >= view.y0 && b.y0 <= view.y1;
    };
    // A shape has a hair's width at least, in what is lit a little more.
    auto width = [&](const SketchShape& sh, bool on) { return std::max(sh.width * at.mm, (on ? 2.2f : 0.9f)); };

    // What is not lit first, all of an ink and a width in one path; then what is.
    for (const bool on : {false, true}) {
        std::map<std::pair<SketchInk, int>, RasterPath> lines;
        std::map<SketchInk, RasterPath> areas;
        std::vector<const SketchShape*> texts;
        for (const SketchShape& sh : s.shapes) {
            if (sh.pts.empty() || lit(sh) != on || !in_view(sh)) continue;
            if (!sh.text.empty()) texts.push_back(&sh);
            else if (sh.area) trace(&areas[sh.ink], sh);
            else trace(&lines[{sh.ink, static_cast<int>(std::lround(width(sh, on) * 16))}], sh);
        }
        for (int k = 0; k <= static_cast<int>(SketchInk::kLabel); ++k) {
            const SketchInk ink = static_cast<SketchInk>(k);
            DiagramColour c = ink_of(ink, pal);
            if (on && !s.layout) c = accent;
            else if (on && ink == SketchInk::kZone) c = towards(ground, accent, 0.28f);
            else if (on && (ink == SketchInk::kSilk || ink == SketchInk::kVia)) c = accent;
            else if (on) c = towards(c, pal.of(kMdText), 0.18f);
            else if (any && ink != SketchInk::kHole) c = towards(c, ground, ink == SketchInk::kEdge ? 0.3f : 0.72f);
            if (const auto it = areas.find(ink); it != areas.end()) dr.shape(std::move(it->second), c);
            for (auto& [key, path] : lines)
                if (key.first == ink) dr.shape(std::move(path), {}, c, static_cast<float>(key.second) / 16, {}, RasterStroke::kRound);
        }
        for (const SketchShape* t : texts) words(*t, on ? accent : any ? towards(ink_of(t->ink, pal), ground, 0.55f) : ink_of(t->ink, pal), on);
    }
    // A pin chosen ringed; a lit net's parts named beside their pads, where the drawing's own words are too small.
    std::set<std::string> named;
    for (const SketchShape& sh : s.shapes)
        if (sh.part >= 0 && sh.text == s.parts[static_cast<size_t>(sh.part)] && sh.size * at.mm >= st.size * 0.9f && in_view(sh)) named.insert(sh.text);
    const std::vector<Bounds> bounds = part_bounds(s);
    for (const SketchShape& sh : s.shapes) {
        if (sh.part < 0 || sh.pin.empty() || !in_view(sh)) continue;
        const std::string& ref = s.parts[static_cast<size_t>(sh.part)];
        if (ref == shown.pick.part && sh.pin == shown.pick.pin) {
            Bounds b;
            b.add(sh);
            const RasterPoint m = px({(b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2});
            RasterPath ring;
            const float r = std::max(b.x1 - b.x0, b.y1 - b.y0) * at.mm / 2 + 5;
            ring.ellipse(m.x, m.y, r, r);
            dr.shape(std::move(ring), {}, accent, 2);
        }
        if (s.layout && lit(sh) && named.insert(ref).second) {
            const Bounds& b = bounds[static_cast<size_t>(sh.part)];
            const RasterPoint m = px({(b.x0 + b.x1) / 2, b.y0});
            const float w = font.width(ref, st.size, true);
            RasterPath back;
            back.rect(m.x - w / 2 - 3, m.y - st.size * 1.5f, w + 6, st.size * 1.35f, 3);
            dr.shape(std::move(back), ground);
            dr.text(ref, m.x, m.y - st.size * 0.45f, st.size, pal.of(kMdText), font, 1, true);
        }
    }
    dr.text(s.layout ? s.name : "Schematic " + s.name, side, side + st.size, st.size * 1.15f, pal.of(kMdText), font, 0, true);
    const std::string under = !shown.pick.empty() && !any ? shown.heading + " (not on this drawing)" : shown.heading;
    dr.text(under, side, side + st.size * 2.7f, st.size, any ? accent : pal.of(kMdMuted), font);
    if (s.layout) {
        // What the colours are.
        float x = at.w - side;
        for (const auto& [k, name] : {std::pair{SketchInk::kFront, "front"}, {SketchInk::kInner, "inside"}, {SketchInk::kBack, "back"}}) {
            if (!std::ranges::any_of(s.shapes, [&](const SketchShape& sh) { return sh.ink == k; })) continue;
            dr.text(name, x, side + st.size, st.size, pal.of(kMdMuted), font, 2);
            x -= font.width(name, st.size) + st.size * 1.4f;
            RasterPath q;
            q.rect(x, side + st.size * 0.2f, st.size, st.size, 2);
            dr.shape(std::move(q), ink_of(k, pal));
            x -= st.size;
        }
    }
    diagram_paint(dr, unit, font, &img);
    return img;
}

BoardPick sketch_hit(const BoardSketch& s, const SketchAt& at, float px, float py) {
    const float x = (px - at.dx) / at.mm, y = (py - at.dy) / at.mm, near = 4 / at.mm;
    const SketchShape* best = nullptr;
    float how = near;
    bool best_pin = false;
    for (const SketchShape& sh : s.shapes) {
        if (sh.net < 0 && sh.pin.empty()) continue;
        if (!sh.text.empty() || sh.ink == SketchInk::kZone) continue;
        const bool pin = !sh.pin.empty();
        const float d = away(sh, x, y);
        if (d > near || (best_pin && !pin)) continue;
        if (best && best_pin == pin && d >= how) continue;
        best = &sh, how = d, best_pin = pin;
    }
    BoardPick out;
    if (best) {
        if (best->net >= 0) out.net = s.nets[static_cast<size_t>(best->net)].name;
        if (best_pin && best->part >= 0) out.part = s.parts[static_cast<size_t>(best->part)], out.pin = best->pin;
        return out;
    }
    float least = 1e18f;
    const std::vector<Bounds> parts = part_bounds(s);
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].any() && parts[i].holds(x, y) && parts[i].area() < least) least = parts[i].area(), out.part = s.parts[i];
    if (!out.empty()) return out;
    for (const SketchShape& sh : s.shapes)
        if (sh.ink == SketchInk::kZone && sh.net >= 0 && away(sh, x, y) <= 0) out.net = s.nets[static_cast<size_t>(sh.net)].name;
    return out;
}

bool sketch_middle(const BoardSketch& s, const SketchAt& at, const SketchShown& shown, RasterPoint* out) {
    const BoardPick& p = shown.pick;
    Bounds b;
    if (!p.part.empty()) {
        for (const SketchShape& sh : s.shapes)
            if (is_pick_part(s, sh, p) && (p.pin.empty() ? sh.text.empty() : sh.pin == p.pin)) b.add(sh);
    } else {
        const std::vector<bool> nets = sketch_lit(s, shown);
        for (const SketchShape& sh : s.shapes)
            if (!b.any() && sh.pin.empty() && sh.net >= 0 && nets[static_cast<size_t>(sh.net)] && sh.pts.size() > 1 && sh.ink != SketchInk::kZone && sh.text.empty()) {
                b.add(sh.pts[0]);
                b.add(sh.pts[1]);
            }
        if (!b.any()) b = lit_bounds(s, shown, nets);
    }
    if (!b.any()) return false;
    *out = {at.dx + (b.x0 + b.x1) / 2 * at.mm, at.dy + (b.y0 + b.y1) / 2 * at.mm};
    return true;
}

}  // namespace blit

#include "kicadpcb.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace blit {

namespace {

float f(double v) { return static_cast<float>(v); }
RasterPoint point(const Sx* at) { return at ? RasterPoint{f(at->num(1)), f(at->num(2))} : RasterPoint{}; }

// A point of something placed at `o`, turned by `deg` (anticlockwise as seen, y down).
struct Turn {
    double x = 0, y = 0, c = 1, s = 0;
    Turn(double ox, double oy, double deg) : x(ox), y(oy), c(std::cos(deg * M_PI / 180)), s(std::sin(deg * M_PI / 180)) {}
    RasterPoint operator()(double px, double py) const { return {f(x + px * c + py * s), f(y - px * s + py * c)}; }
    RasterPoint operator()(RasterPoint p) const { return (*this)(static_cast<double>(p.x), static_cast<double>(p.y)); }
};

// The points of a (pts ...): its corners, and its arcs.
std::vector<RasterPoint> points(const Sx* pts) {
    std::vector<RasterPoint> out;
    if (!pts) return out;
    for (const Sx& e : pts->list) {
        if (e.head() == "xy") out.push_back(point(&e));
        else if (e.head() == "arc") sketch_arc(&out, point(e.get("start")), point(e.get("mid")), point(e.get("end")));
    }
    return out;
}

bool yes(const Sx* e) { return e && e->str(1) != "no" && e->str(1) != "none"; }

bool hidden(const Sx& e) {
    if (const Sx* h = e.get("hide")) return h->str(1) != "no";
    for (const Sx& a : e.list)
        if (!a.is_list && a.atom == "hide") return true;
    const Sx* fx = e.get("effects");
    return fx && hidden(*fx);
}

bool copper_side(const std::string& layer, SketchInk* ink) {
    if (!layer.ends_with(".Cu")) return false;
    *ink = layer == "F.Cu" ? SketchInk::kFront : layer == "B.Cu" ? SketchInk::kBack : SketchInk::kInner;
    return true;
}

struct Reader {
    KicadBoard out;
    std::map<std::string, std::string> numbers;  // a net's number (up to KiCad 9) to its name
    std::map<std::string, size_t> nets;          // by name, in out.nets
    std::map<std::string, i32> parts;            // by reference, in the sketch's

    size_t net(const std::string& name) {
        const auto [it, fresh] = nets.try_emplace(name, out.nets.size());
        if (fresh) {
            out.nets.push_back({});
            out.nets.back().name = name;
            out.sketch.nets.push_back({name, {}});
        }
        return it->second;
    }
    // The net an item is on: (net 3 "GND"), (net 3), or (net "GND"); -1 none.
    i32 net_of(const Sx& item) {
        const Sx* n = item.get("net");
        if (!n) return -1;
        std::string name = n->str(2);
        if (n->list.size() < 3) {
            const auto it = numbers.find(n->str(1));
            name = it != numbers.end() ? it->second : n->str(1);
        }
        return name.empty() || name == "0" ? -1 : static_cast<i32>(net(name));
    }
    static std::string id_of(const Sx& e) {
        const Sx* u = e.get("uuid") ? e.get("uuid") : e.get("tstamp");
        return u ? u->str(1) : std::string();
    }
    void shape(SketchInk ink, bool area, double width, std::vector<RasterPoint> pts, i32 n = -1, i32 part = -1, const std::string& pin = {}) {
        if (pts.empty()) return;
        SketchShape s;
        s.ink = ink, s.area = area, s.width = f(width), s.pts = std::move(pts), s.net = n, s.part = part, s.pin = pin;
        out.sketch.shapes.push_back(std::move(s));
    }

    void track(const Sx& e, bool arc) {
        const std::string layer = e.get("layer") ? e.get("layer")->str(1) : "";
        SketchInk ink{};
        if (!copper_side(layer, &ink)) return;
        std::vector<RasterPoint> pts;
        if (arc) sketch_arc(&pts, point(e.get("start")), point(e.get("mid")), point(e.get("end")));
        else pts = {point(e.get("start")), point(e.get("end"))};
        const i32 n = net_of(e);
        if (n >= 0) {
            KicadCopper& c = out.nets[static_cast<size_t>(n)];
            for (size_t i = 0; i + 1 < pts.size(); ++i) c.mm += static_cast<double>(std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y));
            ++c.tracks;
            if (std::ranges::find(c.layers, layer) == c.layers.end()) c.layers.push_back(layer);
            item(id_of(e), n, {});
        }
        shape(ink, false, e.get("width") ? e.get("width")->num(1) : 0.2, std::move(pts), n);
    }
    void item(const std::string& id, i32 n, const BoardPick& of) {
        if (id.empty()) return;
        BoardPick p = of;
        if (n >= 0) p.net = out.nets[static_cast<size_t>(n)].name, out.nets[static_cast<size_t>(n)].ids.push_back(id);
        out.items[id] = p;
    }
    void via(const Sx& e) {
        const i32 n = net_of(e);
        if (n >= 0) ++out.nets[static_cast<size_t>(n)].vias, item(id_of(e), n, {});
        const RasterPoint at = point(e.get("at"));
        const double size = e.get("size") ? e.get("size")->num(1) : 0.6, drill = e.get("drill") ? e.get("drill")->num(1) : size / 2;
        shape(SketchInk::kVia, true, 0, sketch_circle(at, f(size / 2)), n);
        shape(SketchInk::kHole, true, 0, sketch_circle(at, f(drill / 2)));
    }
    void zone(const Sx& e) {
        const i32 n = net_of(e);
        if (n < 0) return;  // (a keep-out, or on no net)
        item(id_of(e), n, {});
        for (const Sx* p : e.all("filled_polygon")) {
            shape(SketchInk::kZone, true, 0, points(p->get("pts")), n);
            out.nets[static_cast<size_t>(n)].zone = true;
        }
    }

    void pad(const Sx& e, const Turn& place, i32 part, const KicadPlaced& of) {
        const std::string number = e.str(1), kind = e.str(2), form = e.str(3);
        const Sx* at = e.get("at");
        const Sx* size = e.get("size");
        if (!at || !size) return;
        const RasterPoint mid = place(at->num(1), at->num(2));
        const Turn t(static_cast<double>(mid.x), static_cast<double>(mid.y), at->num(3));  // (its angle has its footprint's in it)
        SketchInk ink = SketchInk::kFront;
        bool copper = false, through = false;
        if (const Sx* layers = e.get("layers"))
            for (size_t i = 1; i < layers->list.size(); ++i) {
                const std::string l = layers->str(i);
                if (l == "*.Cu" || l == "F&B.Cu") copper = through = true;
                else if (!copper && copper_side(l, &ink)) copper = true;
            }
        if (through) ink = SketchInk::kVia;
        const double w = size->num(1), h = size->num(2);
        double dx = 0, dy = 0;
        if (const Sx* drill = e.get("drill"))
            if (const Sx* off = drill->get("offset")) dx = off->num(1), dy = off->num(2);
        const i32 n = copper ? net_of(e) : -1;
        if (copper) {
            if (form == "circle") {
                shape(ink, true, 0, sketch_circle(t(dx, dy), f(w / 2)), n, part, number);
            } else if (form == "oval") {
                const double r = std::min(w, h), x = (w - r) / 2, y = (h - r) / 2;
                if (x == 0 && y == 0) shape(ink, true, 0, sketch_circle(t(dx, dy), f(w / 2)), n, part, number);
                else shape(ink, false, r, {t(dx - x, dy - y), t(dx + x, dy + y)}, n, part, number);
            } else {
                // A rectangle, its corners rounded (roundrect) where it says so; a custom one's anchor.
                const double r = form == "roundrect" ? std::min(w, h) * (e.get("roundrect_rratio") ? e.get("roundrect_rratio")->num(1) : 0.25) : 0;
                std::vector<RasterPoint> pts;
                const double x = w / 2, y = h / 2;
                const double corner[4][2] = {{x - r, y - r}, {-x + r, y - r}, {-x + r, -y + r}, {x - r, -y + r}};
                for (int c = 0; c < 4; ++c)
                    for (int k = 0; k <= (r > 0 ? 4 : 0); ++k) {
                        const double a = (c + k / 4.0) * M_PI / 2;
                        pts.push_back(t(dx + corner[c][0] + r * std::cos(a), dy + corner[c][1] + r * std::sin(a)));
                    }
                shape(ink, true, 0, std::move(pts), n, part, number);
            }
            if (const Sx* more = e.get("primitives"))
                for (const Sx* p : more->all("gr_poly")) {
                    std::vector<RasterPoint> pts = points(p->get("pts"));
                    for (RasterPoint& q : pts) q = t(q);
                    shape(ink, true, 0, std::move(pts), n, part, number);
                }
        }
        if (const Sx* drill = e.get("drill"); drill && kind.ends_with("thru_hole")) {
            const bool oval = drill->str(1) == "oval";
            const double a = drill->num(oval ? 2 : 1), b = oval ? drill->num(3) : a, r = std::min(a, b);
            if (oval && a != b) shape(SketchInk::kHole, false, r, {t((r - a) / 2, (r - b) / 2), t((a - r) / 2, (b - r) / 2)});
            else if (r > 0) shape(SketchInk::kHole, true, 0, sketch_circle(t(0, 0), f(r / 2)));
        }
        if (!copper || number.empty()) return;
        BoardPick p;
        p.part = of.ref, p.pin = number;
        item(id_of(e), n, p);
        if (n < 0) return;
        KicadCopper& c = out.nets[static_cast<size_t>(n)];
        if (std::ranges::any_of(c.pads, [&](const KicadNode& k) { return k.ref == of.ref && k.pin == number; })) return;  // (a pad in several pieces)
        c.pads.push_back({of.ref, number, e.get("pinfunction") ? e.get("pinfunction")->str(1) : "", e.get("pintype") ? e.get("pintype")->str(1) : ""});
        out.sketch.nets[static_cast<size_t>(n)].pins.emplace_back(of.ref, number);
    }

    // A line, rectangle, circle, arc or polygon of the drawing ("fp" in a footprint, "gr" on the board).
    void graphic(const Sx& e, const Turn& place, i32 part) {
        const std::string kind = e.head().substr(3), layer = e.get("layer") ? e.get("layer")->str(1) : "";
        const bool edge = layer == "Edge.Cuts", silk = layer.ends_with(".SilkS") || layer.ends_with(".Silkscreen");
        if (!edge && !silk) return;
        const Sx* stroke = e.get("stroke");
        const double width = stroke && stroke->get("width") ? stroke->get("width")->num(1) : e.get("width") ? e.get("width")->num(1) : 0.1;
        const RasterPoint a = point(e.get("start")), b = point(e.get("end"));
        std::vector<RasterPoint> pts;
        if (kind == "line") pts = {a, b};
        else if (kind == "rect") pts = {a, {b.x, a.y}, b, {a.x, b.y}, a};
        else if (kind == "circle") {
            const RasterPoint c = point(e.get("center"));
            pts = sketch_circle(c, std::hypot(b.x - c.x, b.y - c.y));
        } else if (kind == "arc" && e.get("mid")) sketch_arc(&pts, a, point(e.get("mid")), b);
        else if (kind == "poly") pts = points(e.get("pts"));
        else if (kind == "curve") pts = points(e.get("pts"));  // (its control points: near enough)
        if (kind == "poly" && !pts.empty() && !yes(e.get("fill"))) pts.push_back(pts.front());
        for (RasterPoint& p : pts) p = place(p);
        shape(edge ? SketchInk::kEdge : SketchInk::kSilk, kind == "poly" && yes(e.get("fill")) && !edge, width, std::move(pts), -1, part);
    }

    void footprint(const Sx& e) {
        KicadPlaced p;
        p.footprint = e.str(1), p.id = id_of(e);
        p.back = e.get("layer") && e.get("layer")->str(1) == "B.Cu";
        if (const Sx* at = e.get("at")) p.x = at->num(1), p.y = at->num(2), p.angle = at->num(3);
        const Sx* said = nullptr;
        for (const Sx* q : e.all("property")) {
            if (q->str(1) == "Reference") p.ref = q->str(2), said = q;
            else if (q->str(1) == "Value") p.value = q->str(2);
        }
        for (const Sx* q : e.all("fp_text")) {  // (up to KiCad 7)
            if (q->str(1) == "reference" && p.ref.empty()) p.ref = q->str(2), said = q;
            else if (q->str(1) == "value" && p.value.empty()) p.value = q->str(2);
        }
        const Turn place(p.x, p.y, p.angle);
        i32 part = -1;
        if (!p.ref.empty() && !p.ref.ends_with("**")) {
            const auto [it, fresh] = parts.try_emplace(p.ref, static_cast<i32>(out.sketch.parts.size()));
            if (fresh) out.sketch.parts.push_back(p.ref);
            part = it->second;
            if (!p.id.empty()) out.items[p.id] = {{}, p.ref, {}};
        }
        for (const Sx& c : e.list) {
            if (c.head() == "pad") pad(c, place, part, p);
            else if (c.head().starts_with("fp_") && c.head() != "fp_text") graphic(c, place, part);
            // (Its words and lines are chosen in KiCad each on its own: it.)
            if (part >= 0 && c.head() != "pad")
                if (const std::string id = id_of(c); !id.empty()) out.items.try_emplace(id, BoardPick{{}, p.ref, {}});
        }
        const std::string layer = said && said->get("layer") ? said->get("layer")->str(1) : "";
        if (said && said->get("at") && !hidden(*said) && (layer.ends_with(".SilkS") || layer.ends_with(".Silkscreen"))) {
            SketchShape s;
            s.ink = SketchInk::kSilk, s.text = p.ref, s.align = 1, s.part = part;
            s.pts = {place(said->get("at")->num(1), said->get("at")->num(2))};
            const Sx *fx = said->get("effects"), *font = fx ? fx->get("font") : nullptr;
            s.size = font && font->get("size") ? f(font->get("size")->num(1)) : 1.0f;
            const double a = std::fmod(std::fmod(said->get("at")->num(3), 180) + 180, 180);
            s.angle = f(a > 90 ? a - 180 : a);
            out.sketch.shapes.push_back(std::move(s));
        }
        if (part >= 0) out.parts.push_back(std::move(p));
    }

    void top(const Sx& e) {
        const std::string& h = e.head();
        if (h == "net") {
            numbers[e.str(1)] = e.str(2);
            if (!e.str(2).empty()) net(e.str(2));
        } else if (h == "footprint" || h == "module") footprint(e);
        else if (h == "segment" || h == "arc") track(e, h == "arc");
        else if (h == "via") via(e);
        else if (h == "zone") zone(e);
        else if (h.starts_with("gr_") && h != "gr_text") graphic(e, Turn(0, 0, 0), -1);
        // (Of no net and no part: known, and nothing.)
        if (const std::string id = id_of(e); !id.empty()) out.items.try_emplace(id, BoardPick{});
    }
};

}  // namespace

const KicadCopper* KicadBoard::net(std::string_view name) const {
    const auto it = std::ranges::find(nets, name, &KicadCopper::name);
    return it == nets.end() ? nullptr : &*it;
}

const KicadPlaced* KicadBoard::part(std::string_view ref) const {
    const auto it = std::ranges::find(parts, ref, &KicadPlaced::ref);
    return it == parts.end() ? nullptr : &*it;
}

std::string KicadBoard::net_at(std::string_view ref, std::string_view pad, bool* there) const {
    *there = false;
    for (const auto& [id, p] : items)
        if (p.part == ref && p.pin == pad) {
            *there = true;
            if (!p.net.empty()) return p.net;
        }
    return {};
}

KicadBoard kicad_board(std::string_view t) {
    Reader r;
    r.out.sketch.name = "Board", r.out.sketch.layout = true;
    // Its items one at a time (a board may be tens of megabytes, most of it zones).
    size_t i = t.find("(kicad_pcb");
    if (i == std::string_view::npos || t.substr(0, i).find_first_not_of(" \t\r\n") != std::string_view::npos) return std::move(r.out);
    r.out.ok = true;
    int depth = 0;
    size_t from = 0;
    for (++i; i < t.size(); ++i) {
        if (t[i] == '"') {
            for (++i; i < t.size() && t[i] != '"'; ++i)
                if (t[i] == '\\') ++i;
        } else if (t[i] == '(') {
            if (depth++ == 0) from = i;
        } else if (t[i] == ')') {
            if (depth == 0) break;
            if (--depth == 0) r.top(sx_parse(t.substr(from, i + 1 - from)));
        }
    }
    sketch_bounds(&r.out.sketch);
    std::ranges::sort(r.out.nets, {}, &KicadCopper::name);
    std::ranges::sort(r.out.parts, {}, &KicadPlaced::ref);
    return std::move(r.out);
}

KicadDesign kicad_board_design(const KicadBoard& b) {
    KicadDesign d;
    for (const KicadPlaced& p : b.parts) d.parts.push_back({p.ref, p.value, {}, p.footprint, "/"});
    for (const KicadCopper& n : b.nets)
        if (!n.pads.empty()) d.nets.push_back({n.name, n.pads});
    return d;
}

std::string kicad_copper_words(const KicadCopper& n) {
    auto count = [](size_t k, const char* one) { return std::to_string(k) + " " + one + (k == 1 ? "" : "s"); };
    std::string s = count(n.pads.size(), "pad");
    if (n.tracks == 0 && !n.zone) return s + (n.pads.size() > 1 ? ", not routed yet" : "");
    if (n.tracks) {
        char b[48];
        std::snprintf(b, sizeof b, ", %.1f mm on ", n.mm);
        s += b;
        for (size_t i = 0; i < n.layers.size(); ++i) s += (i == 0 ? "" : i + 1 == n.layers.size() ? " and " : ", ") + n.layers[i];
    }
    if (n.vias) s += ", " + count(n.vias, "via");
    if (n.zone) s += ", a filled area";
    return s;
}

}  // namespace blit

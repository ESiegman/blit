// A chip's layout as a Floorplan (floorplan.hpp): the DEF that OpenROAD
// and every other place-and-route tool writes (LEF/DEF 5.8), and the LEF,
// route guides and congestion report beside it. The tiles are the global
// router's cells. How full one is: the signal wires that leave it for the
// next one, on the layers the design is routed on, of the tracks that cross
// the same edge, less those the power straps lie on.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>

#include "floorplan.hpp"
#include "strutil.hpp"

namespace blit {

bool floorplan_def_is(std::string_view text);
bool floorplan_def_read(std::string_view text, const FloorplanBeside& beside, Floorplan* out, std::string* why);

namespace {

constexpr u32 kMostTiles = 600;       // a side: more, and several of the router's cells are one tile
constexpr double kSomeWires = 0.01;   // a layer with less of the wires than this is not one the design is routed on (the cells' own)
constexpr std::string_view kFlattened = "(flattened)";

// LEF's and DEF's words: parted by blanks, a comment from # to its line's
// end, a string in quotes one word.
class Words {
public:
    explicit Words(std::string_view s) : s_(s) {}
    std::string_view next() {
        for (;;) {
            while (at_ < s_.size() && blank(s_[at_])) ++at_;
            if (at_ >= s_.size()) return {};
            if (s_[at_] != '#') break;
            at_ = std::min(s_.find('\n', at_), s_.size());
        }
        const size_t from = at_;
        if (s_[at_] == '"') {
            at_ = s_.find('"', at_ + 1);
            at_ = at_ == std::string_view::npos ? s_.size() : at_ + 1;
            return s_.substr(from, at_ - from);
        }
        while (at_ < s_.size() && !blank(s_[at_])) ++at_;
        return s_.substr(from, at_ - from);
    }
    bool over() const { return at_ >= s_.size(); }
    void to(std::string_view stop) {  // (past the next of it)
        for (std::string_view w = next(); !w.empty() && w != stop;) w = next();
    }

private:
    static bool blank(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }
    std::string_view s_;
    size_t at_ = 0;
};

double number(std::string_view s) {
    double v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

// A name with DEF's own backslashes out: u_acc.sum\[3\] is u_acc.sum[3].
std::string plain(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] != '\\' || i + 1 == s.size()) out += s[i];
    return out;
}

bool digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); }

// A name a tool made up, which says nothing of the sources: yosys's and
// ABC's _0123_, and what the placer, the router and the clock tree add
// (OpenROAD's: net12, clkbuf_2_1__f_clk, input16, rebuffer3).
bool made_up(std::string_view n) {
    n = n.substr(n.find_last_of("./") + 1);
    if (n.size() > 2 && n.front() == '_' && n.back() == '_' && digits(n.substr(1, n.size() - 2))) return true;
    if (n.starts_with("clkbuf_") || n.starts_with("clknet_") || n.starts_with("clkload") || n.starts_with("delaybuf_") || n.starts_with("$")) return true;
    for (const std::string_view p : {"net", "input", "output", "place", "rebuffer", "fanout", "hold", "wire", "split", "clone", "load_slew", "max_cap", "max_length", "gate", "repeater", "ANTENNA_", "one_", "zero_"})
        if (n.starts_with(p) && digits(n.substr(p.size()))) return true;
    return n.starts_with("ANTENNA_");
}

// The signal a register is named after: yosys's "u_acc.sum[3]$_SDFFE_PP0P_".
std::string_view signal_named(std::string_view cell) {
    const size_t cut = cell.find("$_");
    return cut == std::string_view::npos || cut == 0 ? std::string_view() : cell.substr(0, cut);
}

// "u_acc.sum[3]" or "u_acc/sum[3]": the module's path (its parts by dots), and what is left.
void part(std::string_view name, std::string* module, std::string* leaf) {
    const size_t cut = name.find_last_of("./");
    *module = cut == std::string_view::npos ? std::string() : std::string(name.substr(0, cut));
    std::ranges::replace(*module, '/', '.');
    *leaf = std::string(cut == std::string_view::npos ? name : name.substr(cut + 1));
}

// Whether a pin drives its net, where no LEF says: as the open libraries name them.
bool drives(std::string_view pin) {
    static constexpr std::string_view kOut[] = {"Q", "QN", "Q_N", "Y", "X", "Z", "ZN", "S", "CO", "SUM", "COUT", "COUT_N", "GCLK", "GCK", "HI", "LO", "CON", "SN", "CN"};
    return std::ranges::find(kOut, pin) != std::end(kOut);
}

struct Tracks {
    double from = 0, step = 0;
    u32 n = 0;
    // How many lie in [lo, hi).
    u32 in(double lo, double hi) const {
        if (step <= 0 || !n) return 0;
        const double a = std::clamp(std::ceil((lo - from) / step - 1e-9), 0.0, static_cast<double>(n)), b = std::clamp(std::ceil((hi - from) / step - 1e-9), 0.0, static_cast<double>(n));
        return static_cast<u32>(std::max(0.0, b - a));
    }
};

struct Layer {
    Tracks x, y;  // TRACKS X (its wires go up), TRACKS Y (across)
    double across = 0, up = 0;  // the length of its signal wires, each way
    bool goes_across = false, used = false;
    u64 crossings = 0;
};

struct Wire {
    u32 layer = 0;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0, width = 0;
};

// One way's tile edges, from the chip's lower left corner.
struct Edges {
    std::vector<double> at;
    u32 tiles() const { return static_cast<u32>(at.size()) - 1; }
    u32 tile(double v) const {
        const auto it = std::ranges::upper_bound(at, v);
        return static_cast<u32>(std::clamp<std::ptrdiff_t>(it - at.begin() - 1, 0, static_cast<std::ptrdiff_t>(tiles()) - 1));
    }
    float in_tiles(double v) const {
        v = std::clamp(v, at.front(), at.back());
        const u32 t = tile(v);
        return static_cast<float>(t + (v - at[t]) / (at[t + 1] - at[t]));
    }
};

Edges edges_of(double lo, double hi, double from, double step, u32 count) {
    Edges e;
    e.at.push_back(lo);
    if (step > 0) {
        const u32 every = std::max(1u, static_cast<u32>(std::ceil((hi - lo) / step / kMostTiles)));
        for (u32 i = 0; (!count || i < count) && e.at.size() <= kMostTiles; i += every)
            if (const double v = from + i * step; v > e.at.back() + step / 4 && v < hi - step / 4) e.at.push_back(v);
            else if (v >= hi) break;
    }
    e.at.push_back(hi);
    return e;
}

struct Placed {
    std::string_view name, type;
    double x = 0, y = 0;
    bool turned = false;  // (on its side: its width is up)
    std::string signal;   // (it drives, or is named after)
};

struct Port {
    std::string_view name;
    bool in = false, placed = false;
    double x = 0, y = 0;
};

struct Def {
    std::string design;
    double per_um = 1000, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::vector<Layer> layers;
    std::vector<std::string> layer_names;
    std::map<std::string, u32, std::less<>> layer_of;
    Tracks gx, gy;  // the global router's cells
    std::vector<std::pair<double, std::pair<double, double>>> rows;  // each one's y, and from where to where
    double site = 0, row_high = 0;
    std::vector<Placed> cells;
    std::vector<Placed> filler;  // (what fills the rows: only for the widths they show)
    std::unordered_map<std::string_view, u32> by_name;
    std::vector<Port> ports;
    std::vector<Wire> wires, straps;
    std::vector<std::pair<u32, u32>> feeds;  // (a cell, and one it drives; kFpNone: the chip's own pin)
    u32 unplaced = 0;

    u32 layer(std::string_view name) {
        const auto it = layer_of.find(name);
        if (it != layer_of.end()) return it->second;
        layers.emplace_back(), layer_names.emplace_back(name);
        return layer_of[std::string(name)] = static_cast<u32>(layers.size() - 1);
    }
};

// "( x y [ext] )" after its "(": a * is the last point's.
void point(Words& w, double* x, double* y) {
    const std::string_view a = w.next(), b = w.next();
    if (a != "*") *x = number(a);
    if (b != "*") *y = number(b);
    w.to(")");
}

// A net's wires, from after ROUTED (or FIXED, COVER) to the word that ends them, which is given back.
std::string_view wires_read(Words& w, bool special, Def* d, std::vector<Wire>* out) {
    for (;;) {
        Wire at;
        at.layer = d->layer(w.next());
        if (special) at.width = number(w.next());
        bool first = true;
        double x = 0, y = 0;
        std::string_view t = w.next();
        for (;; t = w.next()) {
            if (t.empty() || t == ";" || t == "NEW") break;
            if (t == "+") {
                t = w.next();
                if (!special || (t != "SHAPE" && t != "STYLE")) return t;  // (the net's next part)
                (void)w.next();
            } else if (t == "TAPERRULE" || t == "STYLE" || t == "MASK") {
                (void)w.next();
            } else if (t == "RECT") {
                w.to(")");
            } else if (t == "VIRTUAL") {
                (void)w.next();
                point(w, &x, &y);
            } else if (t == "(") {
                const double px = x, py = y;
                point(w, &x, &y);
                if (!first && (px != x || py != y)) {
                    at.x0 = std::min(px, x), at.x1 = std::max(px, x), at.y0 = std::min(py, y), at.y1 = std::max(py, y);
                    out->push_back(at);
                }
                first = false;
            }  // (else a via, or how many of it: DO n BY m STEP x y)
        }
        if (t != "NEW") return t;
    }
}

void nets_read(Words& w, bool special, const FloorplanBeside& beside, Def* d) {
    for (std::string_view t = w.next(); !t.empty() && t != "END"; t = w.next()) {
        if (t != "-") continue;
        const std::string_view name = w.next();
        std::optional<u32> from;
        std::vector<u32> to;
        bool conns = true;
        for (t = w.next(); !t.empty() && t != ";";) {
            if (t == "(" && conns) {
                const std::string_view cell = w.next(), pin = w.next();
                w.to(")");
                if (const auto it = special || cell == "PIN" ? d->by_name.end() : d->by_name.find(cell); it != d->by_name.end()) {
                    const auto type = beside.cells.find(d->cells[it->second].type);
                    if (type != beside.cells.end() && !type->second.outputs.empty() ? type->second.outputs.contains(std::string(pin)) : drives(pin)) from = it->second;
                    else to.push_back(it->second);
                } else if (cell == "PIN") {
                    to.push_back(kFpNone);
                }
                t = w.next();
            } else if (t == "+") {
                conns = false;
                t = w.next();
                if (t == "ROUTED" || t == "FIXED" || t == "COVER") t = wires_read(w, special, d, special ? &d->straps : &d->wires);
            } else {
                t = w.next();
            }
        }
        if (from)
            for (const u32 c : to) d->feeds.emplace_back(*from, c);
        if (from && d->cells[*from].signal.empty())
            if (std::string n = plain(name); !made_up(n)) d->cells[*from].signal = std::move(n);
    }
    (void)w.next();
}

void components_read(Words& w, Def* d) {
    for (std::string_view t = w.next(); !t.empty() && t != "END"; t = w.next()) {
        if (t != "-") continue;
        Placed c;
        c.name = w.next(), c.type = w.next();
        bool placed = false, fills = false;
        for (t = w.next(); !t.empty() && t != ";"; t = w.next()) {
            if (t != "+") continue;
            t = w.next();
            if (t == ";") break;
            if (t == "SOURCE") fills = w.next() == "DIST";
            else if (t == "PLACED" || t == "FIXED" || t == "COVER") {
                (void)w.next();
                point(w, &c.x, &c.y);
                const std::string_view way = w.next();
                c.turned = way == "E" || way == "W" || way == "FE" || way == "FW";
                placed = true;
            }
        }
        if (!placed) d->unplaced += !fills;
        else if (fills) d->filler.push_back(std::move(c));
        else d->cells.push_back(std::move(c));
    }
    (void)w.next();
    d->by_name.reserve(d->cells.size());
    for (u32 i = 0; i < d->cells.size(); ++i) d->by_name[d->cells[i].name] = i;
}

void pins_read(Words& w, Def* d) {
    for (std::string_view t = w.next(); !t.empty() && t != "END"; t = w.next()) {
        if (t != "-") continue;
        Port p;
        p.name = w.next();
        bool power = false;
        for (t = w.next(); !t.empty() && t != ";"; t = w.next()) {
            if (t == "DIRECTION") p.in = w.next() == "INPUT";
            else if (t == "USE") {
                const std::string_view u = w.next();
                power = u == "POWER" || u == "GROUND";
            } else if ((t == "PLACED" || t == "FIXED" || t == "COVER") && !p.placed) {
                (void)w.next();
                point(w, &p.x, &p.y);
                p.placed = true;
            }
        }
        if (p.placed && !power) d->ports.push_back(p);
    }
    (void)w.next();
}

void def_read(std::string_view text, const FloorplanBeside& beside, Def* d) {
    Words w(text);
    for (std::string_view t = w.next(); !t.empty(); t = w.next()) {
        if (t == "DESIGN") {
            d->design = plain(w.next());
        } else if (t == "UNITS") {
            (void)w.next(), (void)w.next();
            if (const double n = number(w.next()); n > 0) d->per_um = n;
        } else if (t == "DIEAREA") {  // (a box, or a polygon: the box round it)
            bool first = true;
            double x = 0, y = 0;
            for (t = w.next(); t == "("; t = w.next(), first = false) {
                point(w, &x, &y);
                d->x0 = first ? x : std::min(d->x0, x), d->x1 = first ? x : std::max(d->x1, x);
                d->y0 = first ? y : std::min(d->y0, y), d->y1 = first ? y : std::max(d->y1, y);
            }
            continue;
        } else if (t == "ROW") {
            (void)w.next(), (void)w.next();
            const double x = number(w.next()), y = number(w.next());
            (void)w.next();
            double n = 1, step = 0;
            for (t = w.next(); !t.empty() && t != ";"; t = w.next()) {
                if (t == "DO") n = number(w.next());
                if (t == "STEP") step = number(w.next());
            }
            d->rows.push_back({y, {x, x + n * step}});
            if (step > 0) d->site = step;
            continue;
        } else if (t == "TRACKS" || t == "GCELLGRID") {
            const bool grid = t == "GCELLGRID", x = w.next() == "X";
            Tracks k;
            k.from = number(w.next());
            (void)w.next();
            k.n = static_cast<u32>(std::max(0.0, number(w.next())));
            (void)w.next();
            k.step = number(w.next());
            if (grid) {
                Tracks& into = x ? d->gx : d->gy;
                if (k.n > into.n) into = k;  // (its largest part: the rest is what is left at the edge)
            }
            for (t = w.next(); !t.empty() && t != ";"; t = w.next())
                if (!grid && t != "LAYER" && t != "MASK" && t != "SAMEMASK" && !digits(t)) {
                    Layer& l = d->layers[d->layer(t)];
                    Tracks& into = x ? l.x : l.y;
                    if (!into.n) into = k;
                }
            continue;
        } else if (t == "COMPONENTS" || t == "PINS" || t == "NETS" || t == "SPECIALNETS") {
            const std::string_view what = t;
            w.to(";");
            if (what == "COMPONENTS") components_read(w, d);
            else if (what == "PINS") pins_read(w, d);
            else nets_read(w, what == "SPECIALNETS", beside, d);
            continue;
        } else if (t == "VIAS" || t == "NONDEFAULTRULES" || t == "REGIONS" || t == "BLOCKAGES" || t == "SLOTS" || t == "FILLS" || t == "GROUPS" || t == "SCANCHAINS" || t == "STYLES" || t == "PINPROPERTIES" ||
                   t == "PROPERTYDEFINITIONS") {
            for (std::string_view e = w.next(); !e.empty(); e = w.next())
                if (e == "END" && w.next() == t) break;
            continue;
        } else if (t == "END") {
            break;
        } else if (t == "BEGINEXT") {
            w.to("ENDEXT");
            continue;
        }
        w.to(";");
    }
    std::ranges::sort(d->rows);
    std::map<double, u32> steps;
    for (size_t i = 1; i < d->rows.size(); ++i)
        if (const double h = d->rows[i].first - d->rows[i - 1].first; h > 0) ++steps[h];
    u32 most = 0;
    for (const auto& [h, n] : steps)
        if (n > most) d->row_high = h, most = n;
}

// The width of each type of cell where no LEF gives it: the least there is
// from one of them to what stands after it in its row.
std::map<std::string_view, double> widths_seen(const Def& d) {
    std::vector<const Placed*> all;
    for (const Placed& c : d.cells) all.push_back(&c);
    for (const Placed& c : d.filler) all.push_back(&c);
    std::ranges::sort(all, [](const Placed* a, const Placed* b) { return a->y != b->y ? a->y < b->y : a->x < b->x; });
    std::map<std::string_view, double> out;
    const double most = 16 * d.site;
    for (size_t i = 0; i < all.size(); ++i) {
        double w = most;
        if (i + 1 < all.size() && all[i + 1]->y == all[i]->y && all[i + 1]->x > all[i]->x) w = std::min(most, all[i + 1]->x - all[i]->x);
        const auto [it, fresh] = out.try_emplace(all[i]->type, w);
        if (!fresh) it->second = std::min(it->second, w);
    }
    return out;
}

// A flattened design's gates have no module: one that feeds only cells of
// one module is taken for that module's, from its registers back.
void by_what_they_feed(std::vector<std::pair<u32, u32>>& feeds, std::vector<std::string>* in, Floorplan* p) {
    const size_t n = in->size();
    std::vector<u32> unknown(n);                 // how many of those it feeds have no module yet
    std::vector<const std::string*> only(n);     // the module of the rest
    std::vector<bool> mixed(n);
    std::vector<u32> ready;
    static const std::string kTop;
    std::ranges::sort(feeds, {}, &std::pair<u32, u32>::second);
    auto known = [&](u32 c) { return (*in)[c] != kFlattened; };
    auto tell = [&](u32 from, const std::string* m) {
        if (only[from] && *only[from] != *m) mixed[from] = true;
        only[from] = m;
    };
    for (const auto& [from, to] : feeds) {
        if (known(from)) continue;
        if (to == kFpNone) tell(from, &kTop);
        else if (known(to)) tell(from, &(*in)[to]);
        else ++unknown[from];
    }
    for (u32 c = 0; c < n; ++c)
        if (!known(c) && !unknown[c] && !mixed[c]) ready.push_back(c);
    while (!ready.empty()) {
        const u32 c = ready.back();
        ready.pop_back();
        // (One that feeds nothing, or only such, says nothing of those that feed it.)
        const bool says = only[c];
        if (says) (*in)[c] = *only[c], p->cells[c].guessed = true;
        for (auto it = std::ranges::lower_bound(feeds, c, {}, &std::pair<u32, u32>::second); it != feeds.end() && it->second == c; ++it) {
            const u32 from = it->first;
            if (known(from)) continue;
            if (says) tell(from, &(*in)[c]);
            if (--unknown[from] == 0 && !mixed[from]) ready.push_back(from);
        }
    }
}

// The tile edges a wire along its layer's way crosses, each counted in the tile before it.
struct Crossed {
    std::vector<u32> across, up;
};
template <class Fn>
void each_crossing(const Edges& along, double lo, double hi, Fn fn) {
    for (u32 t = along.tile(lo); t + 1 < along.tiles() && along.at[t + 1] < hi; ++t)
        if (along.at[t + 1] > lo) fn(t);
}

}  // namespace

bool floorplan_def_is(std::string_view text) {
    // (Its first statements: VERSION, DIVIDERCHAR, BUSBITCHARS, DESIGN, after any comments.)
    Words w(text.substr(0, 64 << 10));
    for (int i = 0; i < 16; ++i) {
        const std::string_view t = w.next();
        if (t == "DESIGN") return true;
        if (t != "VERSION" && t != "DIVIDERCHAR" && t != "BUSBITCHARS" && t != "NAMESCASESENSITIVE" && t != "TECHNOLOGY") return false;
        w.to(";");
    }
    return false;
}

void floorplan_lef_read(std::string_view text, FloorplanBeside* into) {
    Words w(text);
    FloorplanCell* cell = nullptr;
    std::string_view in, pin;
    for (std::string_view t = w.next(); !t.empty(); t = w.next()) {
        if (t == "PROPERTYDEFINITIONS") {
            for (t = w.next(); !t.empty(); t = w.next())
                if (t == "END" && w.next() == "PROPERTYDEFINITIONS") break;
        } else if (t == "MACRO" && !cell) {
            in = w.next(), pin = {};
            cell = &into->cells[std::string(in)];
        } else if (!cell) {
            continue;
        } else if (t == "END") {
            const std::string_view of = w.next();
            if (!pin.empty() && of == pin) pin = {};
            else if (of == in) cell = nullptr;
        } else if (t == "CLASS" && pin.empty()) {
            cell->block = w.next() == "BLOCK";
            w.to(";");
        } else if (t == "SIZE" && pin.empty()) {
            cell->w = number(w.next());
            (void)w.next();
            cell->h = number(w.next());
            w.to(";");
        } else if (t == "PIN" && pin.empty()) {
            pin = w.next();
        } else if (t == "DIRECTION" && !pin.empty()) {
            if (w.next() == "OUTPUT") cell->outputs.emplace(pin);
        } else if (t == "FOREIGN" || t == "PROPERTY" || t == "SITE") {
            w.to(";");
        }
    }
}

bool floorplan_def_read(std::string_view text, const FloorplanBeside& beside, Floorplan* out, std::string* why) {
    Def d;
    def_read(text, beside, &d);
    if (d.x1 <= d.x0 || d.y1 <= d.y0) return *why = "it does not say how large the chip is (DIEAREA)", false;
    Floorplan& p = *out;
    p.y_up = p.own_routing = true;
    p.design = d.design, p.tool = beside.tool, p.unplaced = d.unplaced;
    char size[64];
    std::snprintf(size, sizeof size, "%.0f \xC3\x97 %.0f \xC2\xB5m", (d.x1 - d.x0) / d.per_um, (d.y1 - d.y0) / d.per_um);
    p.device = (beside.process.empty() ? "" : beside.process + ", ") + size;

    // The tiles.
    const double step = d.row_high > 0 ? 2 * d.row_high : std::max(d.x1 - d.x0, d.y1 - d.y0) / 64;
    const Edges ex = d.gx.step > 0 ? edges_of(d.x0, d.x1, d.gx.from, d.gx.step, d.gx.n) : edges_of(d.x0, d.x1, d.x0, step, 0);
    const Edges ey = d.gy.step > 0 ? edges_of(d.y0, d.y1, d.gy.from, d.gy.step, d.gy.n) : edges_of(d.y0, d.y1, d.y0, step, 0);
    p.w = ex.tiles(), p.h = ey.tiles();
    p.tiles.resize(static_cast<size_t>(p.w) * p.h);
    for (u32 y = 0; y < p.h; ++y)
        for (u32 x = 0; x < p.w; ++x) {
            FpTile& t = p.tiles[p.at(x, y)];
            char at[64];
            std::snprintf(at, sizeof at, "(%.1f, %.1f) \xC2\xB5m", ex.at[x] / d.per_um, ey.at[y] / d.per_um);
            t.name = at;
            t.kind = FpKind::kRouting;  // (round the rows)
        }
    for (const auto& [y, x] : d.rows)
        for (u32 ty = ey.tile(y); ty <= ey.tile(y + d.row_high - 1); ++ty)
            for (u32 tx = ex.tile(x.first); tx <= ex.tile(x.second - 1); ++tx) p.tiles[p.at(tx, ty)].kind = FpKind::kLogic;

    // The cells, each where it stands, and its module: said by its own name, else by the signal it drives.
    const std::map<std::string_view, double> seen = widths_seen(d);
    std::vector<std::string> in;
    std::vector<std::pair<std::string, std::string>> modules;
    auto put = [&](FpCell c, double x, double y, double w, double h) {
        c.tile = p.at(ex.tile(x + w / 2), ey.tile(y + h / 2));
        c.x = ex.in_tiles(x), c.y = ey.in_tiles(y);
        c.w = std::max(ex.in_tiles(x + w) - c.x, 0.02f), c.h = std::max(ey.in_tiles(y + h) - c.y, 0.02f);
        p.cells.push_back(std::move(c));
    };
    std::vector<u32> blocks;
    for (Placed& c : d.cells) {
        FpCell f;
        f.name = plain(c.name), f.type = std::string(c.type);
        std::string module, leaf;
        const std::string_view after = signal_named(f.name);
        if (!after.empty()) c.signal = std::string(after);
        // (A cell of a module kept whole says it itself: u_acc/_12_; a flattened one, only by its signal.)
        part(f.name, &module, &leaf);
        if (!c.signal.empty()) {
            std::string of;
            part(c.signal, &of, &f.near);
            if (const size_t b = f.near.find('['); b != std::string::npos && b > 0) f.near.resize(b);
            if (module.empty()) module = std::move(of);
            else if (of != module) f.near.clear();
        } else if (module.empty() && made_up(f.name)) {
            module = kFlattened;
        }
        double w = 0, h = 0;
        bool block = false;
        if (const auto it = beside.cells.find(c.type); it != beside.cells.end() && it->second.w > 0) w = it->second.w * d.per_um, h = it->second.h * d.per_um, block = it->second.block;
        else if (const bool on_row = std::ranges::binary_search(d.rows, c.y, {}, [](const auto& r) { return r.first; }); on_row && d.site > 0) w = seen.at(c.type), h = d.row_high;
        else w = h = step, block = true;
        if (c.turned) std::swap(w, h);
        in.push_back(std::move(module));
        if (block) blocks.push_back(static_cast<u32>(p.cells.size()));
        put(std::move(f), c.x, c.y, w, h);
    }
    by_what_they_feed(d.feeds, &in, &p);
    // (Nothing says a module: then they are all the top's.)
    if (std::ranges::all_of(in, [](const std::string& m) { return m.empty() || m == kFlattened; }))
        for (std::string& m : in) m.clear();
    // (A register whose wire the flow renamed, putting a buffer at the chip's pin: named after the pin.)
    for (int round = 0; round < 3; ++round)
        for (const auto& [from, to] : d.feeds)
            if (to != kFpNone && in[from].empty() && p.cells[from].near.empty() && !p.cells[to].near.empty() && str_lower(p.cells[to].type).find("buf") != std::string::npos) p.cells[from].near = p.cells[to].near;
    const double dot = std::min((d.x1 - d.x0) / p.w, (d.y1 - d.y0) / p.h) / 3;
    for (const Port& o : d.ports) {
        FpCell f;
        f.name = plain(o.name), f.type = o.in ? "input" : "output", f.port = true;
        f.near = f.name.substr(0, f.name.find('['));
        in.emplace_back();
        put(std::move(f), std::clamp(o.x - dot / 2, d.x0, d.x1 - dot), std::clamp(o.y - dot / 2, d.y0, d.y1 - dot), dot, dot);
    }

    // The wires: which way each layer goes, those that leave a tile, and the tracks there are for them.
    auto wire_along = [](Layer* l, double dx, double dy) { l->across += dx, l->up += dy; };
    for (const Wire& w : d.wires) wire_along(&d.layers[w.layer], w.x1 - w.x0, w.y1 - w.y0);
    p.routed = !d.wires.empty();
    if (!p.routed && !beside.guides.empty()) {
        // (The router's plan: "NET ( x0 y0 x1 y1 layer ... )", boxes of whole tiles.)
        for (const std::string_view line : str_split(beside.guides, '\n')) {
            const std::vector<std::string_view> f = str_split(str_trim(line), ' ');
            if (f.size() < 5 || !(digits(f[0]) || f[0].starts_with('-')) || !d.layer_of.contains(f[4])) continue;
            Wire g{d.layer(f[4]), number(f[0]), number(f[1]), number(f[2]), number(f[3]), 0};
            const double gx = d.gx.step > 0 ? d.gx.step : step, gy = d.gy.step > 0 ? d.gy.step : step;
            if (g.x1 - g.x0 < 1.5 * gx && g.y1 - g.y0 < 1.5 * gy) continue;  // (a via's)
            // (as a wire down its middle)
            if (g.x1 - g.x0 > g.y1 - g.y0) g.y0 = g.y1 = (g.y0 + g.y1) / 2, g.x0 += gx / 2, g.x1 -= gx / 2;
            else g.x0 = g.x1 = (g.x0 + g.x1) / 2, g.y0 += gy / 2, g.y1 -= gy / 2;
            wire_along(&d.layers[g.layer], g.x1 - g.x0, g.y1 - g.y0);
            d.wires.push_back(g);
        }
        p.routed = p.planned = !d.wires.empty();
    }
    for (Layer& l : d.layers) l.goes_across = l.across > l.up;
    std::vector<std::vector<u32>> taken(d.layers.size());  // (each layer's, by tile)
    auto cross = [&](const Wire& w, auto fn) {
        const bool across = d.layers[w.layer].goes_across;
        if (across ? w.x1 == w.x0 : w.y1 == w.y0) return;  // (a jog against its layer's way takes no track of it)
        if (across) each_crossing(ex, w.x0, w.x1, [&](u32 t) { fn(p.at(t, ey.tile((w.y0 + w.y1) / 2)), ex.at[t + 1]); });
        else each_crossing(ey, w.y0, w.y1, [&](u32 t) { fn(p.at(ex.tile((w.x0 + w.x1) / 2), t), ey.at[t + 1]); });
    };
    u64 all = 0;
    for (const Wire& w : d.wires) {
        std::vector<u32>& n = taken[w.layer];
        if (n.empty()) n.resize(p.tiles.size());
        cross(w, [&](u32 tile, double) { ++n[tile], ++d.layers[w.layer].crossings, ++all; });
    }
    for (Layer& l : d.layers) l.used = l.crossings > 0 && static_cast<double>(l.crossings) >= kSomeWires * static_cast<double>(all);
    std::vector<double> across_of(p.tiles.size()), up_of(p.tiles.size());
    bool tracks = false;
    for (size_t i = 0; i < d.layers.size(); ++i) {
        const Layer& l = d.layers[i];
        if (!l.used) continue;
        for (u32 t = 0; t < p.tiles.size(); ++t) {
            FpTile& tile = p.tiles[t];
            u16& into = l.goes_across ? tile.across : tile.up;
            into = static_cast<u16>(std::min(65535u, into + taken[i][t]));
            const u32 x = p.tile_x(t), y = p.tile_y(t), n = l.goes_across ? l.y.in(ey.at[y], ey.at[y + 1]) : l.x.in(ex.at[x], ex.at[x + 1]);
            (l.goes_across ? across_of : up_of)[t] += n;
            tracks = tracks || n;
        }
    }
    // (The straps: the tracks under each, at every edge it crosses.)
    for (const Wire& s : d.straps) {
        const Layer& l = d.layers[s.layer];
        if (!l.used) continue;
        const Tracks& k = l.goes_across ? l.y : l.x;
        const Edges& side = l.goes_across ? ey : ex;
        const double mid = l.goes_across ? s.y0 : s.x0, lo = mid - s.width / 2, hi = mid + s.width / 2;
        cross(s, [&](u32 tile, double) {
            for (u32 r = side.tile(lo); r <= side.tile(hi); ++r) {  // (it may lie over two)
                const u32 t = l.goes_across ? p.at(p.tile_x(tile), r) : p.at(r, p.tile_y(tile));
                (l.goes_across ? across_of : up_of)[t] -= k.in(std::max(lo, side.at[r]), std::min(hi, side.at[r + 1]));
            }
        });
    }
    if (tracks) {
        p.most_known = true;
        for (u32 t = 0; t < p.tiles.size(); ++t) {
            p.tiles[t].across_of = static_cast<u16>(std::clamp(across_of[t], 1.0, 65535.0)), p.tiles[t].up_of = static_cast<u16>(std::clamp(up_of[t], 1.0, 65535.0));
            p.most_across = std::max<u32>(p.most_across, p.tiles[t].across_of), p.most_up = std::max<u32>(p.most_up, p.tiles[t].up_of);
        }
    }
    // Where the global router had no room: "comment: capacity:6 usage:8 ...",
    // "bbox = (2.1, 4.2) - (4.2, 6.3) on Layer metal2" (microns).
    u32 over = 0;
    for (const std::string_view line : str_split(beside.congestion, '\n')) {
        const std::string_view l = str_trim(line);
        if (const size_t n = l.find("congestion:"); l.starts_with("comment:") && n != std::string_view::npos) over = static_cast<u32>(number(l.substr(n + 11)));
        if (!l.starts_with("bbox")) continue;
        double v[4] = {};
        size_t at = 0;
        for (double& n : v) {
            at = l.find_first_of("-0123456789", at);
            if (at != std::string_view::npos && l[at] == '-' && at + 1 < l.size() && l[at + 1] == ' ') at = l.find_first_of("-0123456789", at + 1);  // (the dash between the corners)
            if (at == std::string_view::npos) break;
            n = number(l.substr(at)) * d.per_um;
            at = l.find_first_not_of("-0123456789.", at);
        }
        FpTile& t = p.tiles[p.at(ex.tile((v[0] + v[2]) / 2), ey.tile((v[1] + v[3]) / 2))];
        t.over = static_cast<u16>(std::min(65535u, t.over + std::max(1u, over)));
        over = 0;
    }
    if (!p.routed && !beside.congestion.empty()) p.routed = p.planned = true;

    floorplan_finish(&p, std::move(modules), '.', &in);
    // A macro is every tile's that it covers.
    for (const u32 b : blocks) {
        const FpCell& c = p.cells[b];
        for (u32 y = static_cast<u32>(c.y + 0.5f); y < p.h && static_cast<float>(y) + 0.5f <= c.y + c.h; ++y)
            for (u32 x = static_cast<u32>(c.x + 0.5f); x < p.w && static_cast<float>(x) + 0.5f <= c.x + c.w; ++x) {
                FpTile& t = p.tiles[p.at(x, y)];
                t.kind = FpKind::kMacro;
                if (p.at(x, y) != c.tile) t.cells.push_back(b);
            }
    }
    return true;
}

}  // namespace blit

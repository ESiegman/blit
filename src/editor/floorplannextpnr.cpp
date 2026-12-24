// nextpnr's design (--write FILE.json), as a Floorplan (floorplan.hpp): the
// netlist yosys gave it with, on each cell, where it was put (NEXTPNR_BEL,
// "X4/Y8/SLICEA.K1") and, on each net, its route (ROUTING: "WIRE;PIP;
// STRENGTH;..." , a wire's name its tile and its own, "X4/Y8/H02E0701").
// A cell's module is told by its name (yosys flattens a design into
// "u_fir.u_mac0.p_SB_DFF_Q"), of the instances the nets' hdlname attributes
// give ("u_fir u_mac0 p"); its source by its src, else, where that is only
// yosys's own mapping's, the signal its name starts with.
#include <algorithm>
#include <charconv>
#include <map>
#include <set>
#include <unordered_map>

#include "floorplan.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// The chips nextpnr knows, as its own databases have them (nextpnr 0.10,
// read out through its Python): how large, which rows and columns are not
// logic, the places in a tile of logic, the routing wires a tile starts.
struct Device {
    std::string_view ends;  // the end of arch.type ("hx1k", "lfe5um5g_25f")
    u32 w, h;
    bool y_up;
    std::vector<u32> ram_x, ram_y;  // (all of a row, or of a column between the edges)
    u8 ram_tall;
    std::vector<u32> dsp_y;     // all of a row (dsp_tall 1), or a tile at each edge
    u8 dsp_tall;
    u32 slots, across, up;
};
const std::vector<Device>& devices() {
    static const std::vector<Device> kDevices = {
        {"lp384", 8, 10, true, {}, {}, 1, {}, 1, 8, 14, 14},
        {"x1k", 14, 18, true, {3, 10}, {}, 2, {}, 1, 8, 14, 14},
        {"p1k", 14, 18, true, {3, 10}, {}, 2, {}, 1, 8, 14, 14},
        {"x4k", 34, 34, true, {8, 25}, {}, 2, {}, 1, 8, 14, 14},
        {"lp4k", 34, 34, true, {8, 25}, {}, 2, {}, 1, 8, 14, 14},
        {"x8k", 34, 34, true, {8, 25}, {}, 2, {}, 1, 8, 14, 14},
        {"lp8k", 34, 34, true, {8, 25}, {}, 2, {}, 1, 8, 14, 14},
        {"up3k", 26, 32, true, {6, 19}, {}, 2, {5, 10, 15, 23}, 4, 8, 14, 14},
        {"up5k", 26, 32, true, {6, 19}, {}, 2, {5, 10, 15, 23}, 4, 8, 14, 14},
        {"u4k", 26, 22, true, {6, 19}, {}, 2, {5, 13}, 4, 8, 14, 14},
        {"_12f", 73, 51, false, {}, {25, 37}, 1, {13}, 1, 16, 32, 32},
        {"_25f", 73, 51, false, {}, {25, 37}, 1, {13}, 1, 16, 32, 32},
        {"_45f", 91, 72, false, {}, {10, 34, 58}, 1, {22, 46}, 1, 16, 32, 32},
        {"_85f", 127, 96, false, {}, {22, 46, 70, 82}, 1, {10, 34, 58}, 1, 16, 32, 32},
    };
    return kDevices;
}

// What a cell is, by a word in its type (every family's: ICESTORM_LC, TRELLIS_COMB, OXIDE_EBR, MULT18X18D).
FpKind kind_of(std::string_view type) {
    static constexpr std::pair<std::string_view, FpKind> kWords[] = {
        {"RAMW", FpKind::kLogic}, {"RAM", FpKind::kRam}, {"EBR", FpKind::kRam},  {"DP16K", FpKind::kRam}, {"BSRAM", FpKind::kRam},  {"DSP", FpKind::kDsp},
        {"MULT", FpKind::kDsp},   {"ALU54", FpKind::kDsp}, {"SB_IO", FpKind::kIo}, {"_IO", FpKind::kIo},    {"IOB", FpKind::kIo},     {"LC", FpKind::kLogic},
        {"COMB", FpKind::kLogic}, {"LUT", FpKind::kLogic}, {"FF", FpKind::kLogic}, {"SLICE", FpKind::kLogic}, {"ALU", FpKind::kLogic},
    };
    for (const auto& [word, kind] : kWords)
        if (type.find(word) != std::string_view::npos) return kind;
    return FpKind::kOther;
}

// "X4/Y8/SLICEA.K1": the tile, and the place in it.
bool place(std::string_view s, u32* x, u32* y, std::string_view* rest) {
    if (!s.starts_with('X')) return false;
    const char* const end = s.data() + s.size();
    auto r = std::from_chars(s.data() + 1, end, *x);
    if (r.ec != std::errc() || end - r.ptr < 3 || r.ptr[0] != '/' || r.ptr[1] != 'Y') return false;
    r = std::from_chars(r.ptr + 2, end, *y);
    if (r.ec != std::errc() || r.ptr == end || *r.ptr != '/') return false;
    *rest = s.substr(static_cast<size_t>(r.ptr + 1 - s.data()));
    return *x < 4096 && *y < 4096;
}

// The first of an src attribute's places ("a.v:1.2-3.4|b.v:...") that is
// the design's: not in yosys's own files, whose cells it was mapped to.
bool source(std::string_view src, std::string* file, u32* line, u32* col) {
    while (!src.empty()) {
        const size_t bar = src.find('|');
        const std::string_view one = src.substr(0, bar);
        src = bar == std::string_view::npos ? std::string_view() : src.substr(bar + 1);
        const size_t colon = one.rfind(':');
        if (colon == std::string_view::npos || colon == 0 || one.find("/yosys/") != std::string_view::npos) continue;
        const std::string_view at = one.substr(colon + 1);
        const auto l = std::from_chars(at.data(), at.data() + at.size(), *line);
        if (l.ec != std::errc() || !*line) continue;
        *col = 0;
        if (l.ptr != at.data() + at.size() && *l.ptr == '.') std::from_chars(l.ptr + 1, at.data() + at.size(), *col);
        *file = std::string(one.substr(0, colon));
        return true;
    }
    return false;
}

// The signal a cell is named after, as yosys names what it maps: before the
// first cell's type in it ("u_fir.p_SB_DFF_Q_7_D_SB_LUT4_O": u_fir.p), or a
// memory's block's number ("u_ram.mem.0.0_RAM": u_ram.mem).
std::string_view signal_of(std::string_view cell) {
    if (cell.starts_with('$')) return {};
    for (size_t at = 0; (at = cell.find('.', at)) != std::string_view::npos; ++at)
        if (at + 1 < cell.size() && cell[at + 1] >= '0' && cell[at + 1] <= '9') return cell.substr(0, at);
    for (size_t at = cell.rfind('.') + 1; (at = cell.find('_', at)) != std::string_view::npos; ++at)
        for (const std::string_view type : {"_SB_", "_TRELLIS_", "_LUT", "_CCU2", "_PFUMX", "_L6MUX", "_DP16", "_MULT", "_OXIDE_", "_ALU", "_DFF", "_MUX", "_GENERIC_"})
            if (cell.substr(at).starts_with(type)) return cell.substr(0, at);
    return {};
}

struct Signal {
    std::string file;
    u32 line = 0, col = 0;
};

}  // namespace

bool floorplan_nextpnr_is(std::string_view text) {
    const std::string_view head = text.substr(0, 4096);
    return head.find("Next Generation Place and Route") != std::string_view::npos && head.find("\"creator\"") != std::string_view::npos;
}

bool floorplan_nextpnr_read(std::string_view text, const FloorplanBeside&, Floorplan* out, std::string* why) {
    Floorplan& p = *out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "not JSON at " + doc.error_where(), false;
    json::Value top;
    for (const json::Value m : doc.root()["modules"])
        if (m["cells"].size() > top["cells"].size()) top = m;
    p.tool = "nextpnr";
    p.device = std::string(top["settings"]["arch.type"].str());
    struct At {
        u32 x = 0, y = 0;
    };
    std::vector<At> at;
    u32 w = 0, h = 0;
    for (const json::Value c : top["cells"]) {
        u32 x = 0, y = 0;
        std::string_view bel;
        const json::Value attrs = c["attributes"];
        if (!place(attrs["NEXTPNR_BEL"].str(), &x, &y, &bel)) continue;
        FpCell cell;
        cell.name = std::string(c.key()), cell.type = std::string(c["type"].str()), cell.bel = std::string(bel);
        source(attrs["src"].str(), &cell.file, &cell.line, &cell.col);
        w = std::max(w, x + 1), h = std::max(h, y + 1);
        at.push_back({x, y});
        p.cells.push_back(std::move(cell));
    }
    if (p.cells.empty()) return *why = "none of its cells is placed (written before nextpnr placed it, or by --no-place)", false;
    // The nets: their routes, their places in the sources, the instances they are in.
    std::unordered_map<std::string, Signal> signals;
    std::set<std::string> modules;
    std::map<std::pair<u32, u32>, std::pair<u32, u32>> taken;  // a tile's wires, across and up
    std::map<std::pair<u32, u32>, u32> any;                    // (and all of them, for a family whose names blit does not know)
    for (const json::Value n : top["netnames"]) {
        const json::Value attrs = n["attributes"];
        if (const std::string_view hdl = attrs["hdlname"].str(); hdl.find(' ') != std::string_view::npos) {
            std::string path(hdl.substr(0, hdl.rfind(' ')));
            std::ranges::replace(path, ' ', '.');
            modules.insert(std::move(path));
        }
        Signal s;
        if (source(attrs["src"].str(), &s.file, &s.line, &s.col)) {
            const std::string_view name = n.key();
            const size_t bit = name.ends_with(']') ? name.rfind('[') : std::string_view::npos;
            signals.try_emplace(std::string(name.substr(0, bit)), std::move(s));
        }
        std::string_view route = attrs["ROUTING"].str();
        for (int field = 0; !route.empty(); field = (field + 1) % 3) {
            const size_t e = route.find(';');
            const std::string_view wire = route.substr(0, e);
            route = e == std::string_view::npos ? std::string_view() : route.substr(e + 1);
            u32 x = 0, y = 0;
            std::string_view own;
            if (field != 0 || !place(wire, &x, &y, &own)) continue;
            p.routed = true;
            const FpWire is = floorplan_wire(own);
            if (is == FpWire::kAcross) ++taken[{x, y}].first;
            else if (is == FpWire::kUp) ++taken[{x, y}].second;
            ++any[{x, y}];
        }
    }
    const auto known = std::ranges::find_if(devices(), [&](const Device& d) { return p.device.ends_with(d.ends); });
    const Device* const d = known == devices().end() ? nullptr : &*known;
    if (taken.empty())
        for (const auto& [t, n] : any) taken[t].first = n;
    else if (d) p.most_across = d->across, p.most_up = d->up, p.most_known = true;
    for (const auto& [t, n] : taken) w = std::max(w, t.first + 1), h = std::max(h, t.second + 1);
    p.w = d ? std::max(d->w, w) : w, p.h = d ? std::max(d->h, h) : h;
    p.y_up = d && d->y_up;
    p.tiles.resize(static_cast<size_t>(p.w) * p.h);
    if (d) {
        p.slots[static_cast<size_t>(FpKind::kLogic)] = d->slots;
        auto has = [](const std::vector<u32>& v, u32 n) { return std::ranges::find(v, n) != v.end(); };
        auto tall = [&](u32 x, u32 y, FpKind kind, u8 rows) {  // (the rows above it, whose place is its)
            FpTile& t = p.tiles[p.at(x, y)];
            t.kind = kind;
            for (; t.tall < rows && y + t.tall < p.h; ++t.tall) p.tiles[p.at(x, y + t.tall)].owner = p.at(x, y);
        };
        for (u32 y = 0; y < p.h; ++y)
            for (u32 x = 0; x < p.w; ++x) {
                const bool side = x == 0 || x + 1 == p.w, end = y == 0 || y + 1 == p.h;
                FpTile& t = p.tiles[p.at(x, y)];
                if (t.owner != kFpNone || (side && end)) continue;
                if (side && d->dsp_tall > 1 && has(d->dsp_y, y)) tall(x, y, FpKind::kDsp, d->dsp_tall);
                else if (side || end) t.kind = FpKind::kIo;
                else if (has(d->ram_x, x)) tall(x, y, FpKind::kRam, d->ram_tall);
                else if (has(d->ram_y, y)) t.kind = FpKind::kRam;
                else if (d->dsp_tall == 1 && has(d->dsp_y, y)) t.kind = FpKind::kDsp;
                else t.kind = FpKind::kLogic;
            }
    }
    for (const auto& [t, n] : taken) {
        FpTile& tile = p.tiles[p.at(t.first, t.second)];
        tile.across = static_cast<u16>(std::min(n.first, 65535u)), tile.up = static_cast<u16>(std::min(n.second, 65535u));
        if (!d) tile.kind = FpKind::kLogic;
    }
    for (size_t i = 0; i < p.cells.size(); ++i) {
        FpCell& c = p.cells[i];
        u32 t = p.at(at[i].x, at[i].y);
        if (p.tiles[t].owner != kFpNone) t = p.tiles[t].owner;
        c.tile = t;
        if (!d || p.tiles[t].kind == FpKind::kNone) p.tiles[t].kind = kind_of(c.type);
    }
    // (A design none of whose nets says its instances: by the cells' names.)
    if (modules.empty())
        for (const FpCell& c : p.cells) {
            const std::string_view of = signal_of(c.name), name = of.empty() ? std::string_view(c.name) : of;
            if (const size_t dot = name.rfind('.'); dot != std::string_view::npos && !name.starts_with('$')) modules.emplace(name.substr(0, dot));
        }
    // The signal a mapped cell is named after ("u_fir.out_SB_DFFESR_Q_5_D_SB_LUT4_O": out, of u_fir).
    // (Its net may have another module's name for it: then as its registers say.)
    for (const FpCell& c : p.cells)
        if (const std::string_view of = signal_of(c.name); !of.empty() && !c.file.empty() && c.near.empty()) signals.try_emplace(std::string(of), Signal{c.file, c.line, c.col});
    for (FpCell& c : p.cells) {
        if (!c.file.empty()) continue;
        for (size_t cut = c.name.find_last_of("_$["); cut != std::string::npos && cut > 0; cut = c.name.find_last_of("_$[", cut - 1)) {
            const auto s = signals.find(c.name.substr(0, cut));
            if (s == signals.end()) continue;
            c.file = s->second.file, c.line = s->second.line, c.col = s->second.col;
            const std::string_view of = signal_of(s->first);
            c.near = std::string(of.empty() ? std::string_view(s->first) : of);
            c.near = c.near.substr(c.near.rfind('.') + 1);
            break;
        }
        if (c.file.empty()) c.near = std::string(signal_of(c.name).substr(signal_of(c.name).rfind('.') + 1));
    }
    std::vector<std::pair<std::string, std::string>> named;
    for (const std::string& m : modules) named.emplace_back(m, "");
    floorplan_finish(&p, std::move(named), '.');
    return true;
}

}  // namespace blit

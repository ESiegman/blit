#include "floorplan.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <utility>

#include "gunzip.hpp"
#include "strutil.hpp"
#include "timingpaths.hpp"

namespace blit {

bool floorplan_nextpnr_is(std::string_view text);  // (floorplannextpnr.cpp)
bool floorplan_nextpnr_read(std::string_view text, const FloorplanBeside& beside, Floorplan* out, std::string* why);
bool floorplan_def_is(std::string_view text);  // (floorplandef.cpp)
bool floorplan_def_read(std::string_view text, const FloorplanBeside& beside, Floorplan* out, std::string* why);

namespace {

constexpr std::string_view kMagic = "blit-floorplan 1";
constexpr u32 kMostSide = 4096;  // (no chip has so many tiles a side; a damaged file may say so)

bool digit(char c) { return c >= '0' && c <= '9'; }

std::vector<std::string_view> parted(std::string_view s, char by) {
    std::vector<std::string_view> out;
    for (size_t at = 0;;) {
        const size_t e = s.find(by, at);
        out.push_back(s.substr(at, e == std::string_view::npos ? e : e - at));
        if (e == std::string_view::npos) return out;
        at = e + 1;
    }
}

bool number(std::string_view s, u32* v) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), *v);
    return !s.empty() && r.ec == std::errc() && r.ptr == s.data() + s.size();
}

// What a tile is, by how its type's name starts: AMD's (7-series,
// UltraScale). One with sites and no row is kOther; with none, kNone.
struct TileType {
    std::string_view starts;
    FpKind kind;
    u8 tall;  // rows of the grid it takes (its own, and those above it, which the tool names nothing in)
};
constexpr TileType kTileTypes[] = {
    {"INT_INTERFACE", FpKind::kNone, 1}, {"INT_FEEDTHRU", FpKind::kNone, 1}, {"INT_INTF", FpKind::kNone, 1}, {"INT", FpKind::kRouting, 1},
    {"CLB", FpKind::kLogic, 1},          {"CLE", FpKind::kLogic, 1},         {"BRAM", FpKind::kRam, 5},      {"URAM", FpKind::kRam, 15},
    {"DSP", FpKind::kDsp, 5},            {"LIOB", FpKind::kIo, 2},           {"RIOB", FpKind::kIo, 2},       {"HPIO", FpKind::kIo, 30},
    {"HDIO", FpKind::kIo, 30},           {"HRIO", FpKind::kIo, 30},
};

bool own_is(std::string_view text) { return text.starts_with(kMagic); }

bool own_read(std::string_view text, const FloorplanBeside&, Floorplan* out, std::string* why) {
    Floorplan& p = *out;
    if (!own_is(text)) return *why = "not a floorplan of blit's", false;
    struct Tile {
        u32 x = 0, y = 0;
        std::string_view type, name;
        std::vector<std::string_view> sites;
        TileType is{};
    };
    std::vector<Tile> tiles;
    std::map<std::string_view, u32> by_name;                      // a tile's name: its number in `tiles`
    std::map<std::string_view, std::pair<u32, u32>> by_site;      // a site's: its tile, and which of its sites it is
    std::vector<std::pair<std::string, std::string>> modules;
    std::map<u32, std::set<std::string_view>> taken;              // a tile's routing wires
    std::map<u32, std::vector<u32>> cells_of;
    u32 line_no = 0;
    std::vector<std::pair<u32, std::string>> places;  // (each cell's place in its tile, its site's number first)
    std::vector<u32> cell_tile;
    for (const std::string_view l : parted(text, '\n')) {
        ++line_no;
        if (l.empty() || line_no == 1) continue;
        const std::vector<std::string_view> f = parted(l.ends_with('\r') ? l.substr(0, l.size() - 1) : l, '\t');
        auto at = [&](size_t i) { return i < f.size() ? f[i] : std::string_view(); };
        auto bad = [&](const char* what) { return *why = "line " + std::to_string(line_no) + ": " + what, false; };
        if (f[0] == "tool") p.tool = std::string(at(1));
        else if (f[0] == "device") p.device = std::string(at(1));
        else if (f[0] == "design") p.design = std::string(at(1));
        else if (f[0] == "up") p.y_up = at(1) == "1";
        else if (f[0] == "starts") {
            std::set<std::string_view> across, up;
            for (size_t i = 1; i < f.size(); ++i)
                if (const FpWire w = floorplan_wire(f[i]); w != FpWire::kNot) (w == FpWire::kAcross ? across : up).insert(f[i]);
            p.most_across = std::max(p.most_across, static_cast<u32>(across.size())), p.most_up = std::max(p.most_up, static_cast<u32>(up.size()));
            p.most_known = p.most_across || p.most_up;
        } else if (f[0] == "tile") {
            Tile t;
            if (!number(at(1), &t.x) || !number(at(2), &t.y) || t.x >= kMostSide || t.y >= kMostSide) return bad("a tile's place is not two numbers");
            t.type = at(3), t.name = at(4);
            for (const std::string_view s : parted(at(5), ' '))
                if (!s.empty()) by_site[s] = {static_cast<u32>(tiles.size()), static_cast<u32>(t.sites.size())}, t.sites.push_back(s);
            const auto row = std::ranges::find_if(kTileTypes, [&](const TileType& k) { return t.type.starts_with(k.starts); });
            t.is = row != std::end(kTileTypes) ? *row : TileType{{}, t.sites.empty() ? FpKind::kNone : FpKind::kOther, 1};
            if (t.is.kind != FpKind::kRouting && t.sites.empty()) t.is.kind = FpKind::kNone;  // (HCLK_CLB: no place for a cell)
            by_name[t.name] = static_cast<u32>(tiles.size());
            tiles.push_back(std::move(t));
        } else if (f[0] == "module") {
            modules.emplace_back(at(1), at(2));
        } else if (f[0] == "cell") {
            FpCell c;
            c.name = std::string(at(1)), c.type = std::string(at(5));
            u32 tile = kFpNone, which = 0;
            if (const auto s = by_site.find(at(3)); s != by_site.end()) tile = s->second.first, which = s->second.second;
            else if (const auto n = by_name.find(at(2)); n != by_name.end()) tile = n->second;
            if (tile == kFpNone) return bad("a cell in a tile that is not named before it");
            const std::string_view bel = at(4).substr(at(4).rfind('.') + 1);
            c.bel = std::string(at(3)) + (bel.empty() ? "" : "/" + std::string(bel));
            c.file = std::string(at(6));
            if (!number(at(7), &c.line)) c.line = 0;
            if (c.file.empty() || !c.line) c.file.clear(), c.line = 0;
            places.emplace_back(which, std::string(bel));
            cell_tile.push_back(tile);
            p.cells.push_back(std::move(c));
        } else if (f[0] == "route") {
            const auto t = by_name.find(at(1));
            if (t == by_name.end()) return bad("the routing of a tile that is not named before it");
            std::set<std::string_view>& into = taken[t->second];
            for (size_t i = 2; i < f.size(); ++i) into.insert(f[i]);
            p.routed = true;
        }
    }
    // The rows and columns with nothing in them a cell or a wire can be in
    // left out (a clock's row, the gaps between two columns).
    std::map<u32, u32> xs, ys;
    for (const Tile& t : tiles)
        if (t.is.kind != FpKind::kNone) xs[t.x] = 0, ys[t.y] = 0;
    if (xs.empty()) return *why = "it names no tile with a place for a cell", false;
    for (auto& [x, n] : xs) n = p.w++;
    for (auto& [y, n] : ys) n = p.h++;
    p.tiles.resize(static_cast<size_t>(p.w) * p.h);
    std::vector<u32> placed(tiles.size(), kFpNone);
    for (size_t i = 0; i < tiles.size(); ++i) {
        const Tile& t = tiles[i];
        if (t.is.kind == FpKind::kNone) continue;
        const u32 at = placed[i] = p.at(xs[t.x], ys[t.y]);
        p.tiles[at].kind = t.is.kind;
        p.tiles[at].name = std::string(t.name);
        const auto r = taken.find(static_cast<u32>(i));
        if (r == taken.end()) continue;
        for (const std::string_view w : r->second) {
            const FpWire is = floorplan_wire(w);
            if (is == FpWire::kAcross) ++p.tiles[at].across;
            if (is == FpWire::kUp) ++p.tiles[at].up;
        }
    }
    // A tall tile's other rows (up the screen from it), as far as nothing else is there.
    for (size_t i = 0; i < tiles.size(); ++i) {
        if (placed[i] == kFpNone || tiles[i].is.tall < 2) continue;
        FpTile& t = p.tiles[placed[i]];
        const u32 x = p.tile_x(placed[i]), y = p.tile_y(placed[i]);
        while (t.tall < tiles[i].is.tall) {
            const u32 next = p.y_up ? y + t.tall : y - t.tall;  // (past the edge: wraps to one that is not there)
            if (next >= p.h || p.tiles[p.at(x, next)].kind != FpKind::kNone || p.tiles[p.at(x, next)].owner != kFpNone) break;
            p.tiles[p.at(x, next)].owner = placed[i];
            ++t.tall;
        }
    }
    for (size_t i = 0; i < p.cells.size(); ++i) {
        if (placed[cell_tile[i]] == kFpNone) return *why = p.cells[i].name + " is in a tile with no place for a cell", false;
        p.cells[i].tile = placed[cell_tile[i]];
    }
    // (Its place as the same one of every tile of its kind: by its site's number, not its name.)
    std::vector<std::string> shown(p.cells.size());
    for (size_t i = 0; i < p.cells.size(); ++i) shown[i] = std::exchange(p.cells[i].bel, std::to_string(places[i].first) + "/" + places[i].second);
    floorplan_finish(&p, std::move(modules), '/');
    for (size_t i = 0; i < p.cells.size(); ++i) p.cells[i].bel = std::move(shown[i]);
    return true;
}

}  // namespace

std::string_view floorplan_kind(FpKind k) {
    switch (k) {
        case FpKind::kLogic: return "logic";
        case FpKind::kRam: return "block RAM";
        case FpKind::kDsp: return "DSP";
        case FpKind::kIo: return "I/O";
        case FpKind::kRouting: return "routing";
        case FpKind::kOther: return "clocks and others";
        case FpKind::kMacro: return "macros";
        case FpKind::kNone: break;
    }
    return "";
}

const std::vector<FloorplanFormat>& floorplan_formats() {
    static const std::vector<FloorplanFormat> kFormats = {
        {"nextpnr", ".json", floorplan_nextpnr_is, floorplan_nextpnr_read},
        {"blit", ".floorplan", own_is, own_read},
        {"DEF", ".def", floorplan_def_is, floorplan_def_read},
    };
    return kFormats;
}

bool floorplan_file(std::string_view path, std::string_view text) {
    return std::ranges::any_of(floorplan_formats(), [&](const FloorplanFormat& f) { return path.ends_with(f.extension) && f.is(text); });
}

bool floorplan_read(std::string_view text, Floorplan* out, std::string* why, const FloorplanBeside& beside) {
    if (is_gzip(text)) {  // (a layout packed: "mac.def.gz")
        std::string plain;
        return gunzip(std::string(text), &plain, u64{1} << 30, why) && floorplan_read(plain, out, why, beside);
    }
    for (const FloorplanFormat& f : floorplan_formats())
        if (f.is(text)) {
            *out = {};
            return f.read(text, beside, out, why);
        }
    *why = "not a placed design blit reads (nextpnr's --write FILE.json, a chip's DEF, or a .floorplan)";
    return false;
}

// Vivado's own: UG835's get_tiles, get_sites, get_cells, get_pips; a tile's
// GRID_POINT_X and _Y and TYPE, a cell's LOC, BEL, REF_NAME, FILE_NAME and
// LINE_NUMBER (UG912). A pip is TILE/TYPE.FROM->>TO (<<->> goes both ways).
std::string_view floorplan_vivado_tcl() {
    return R"tcl(# Writes where the open design's cells are and which routing wires it takes,
# as text blit's floorplan reads: blit_floorplan FILE. For a build's own
# script too: source this file, then blit_floorplan build/top.floorplan after
# route_design (or place_design: with no routing in it).
proc blit_floorplan {to} {
    set design [current_design]
    file mkdir [file dirname $to]
    set out [open $to.part w]
    fconfigure $out -encoding utf-8 -translation lf
    puts $out "blit-floorplan 1"
    puts $out "tool\tVivado [version -short]"
    puts $out "device\t[get_property PART $design]"
    puts $out "design\t[get_property -quiet TOP $design]"
    puts $out "up\t0"
    # A wire that goes from tile to tile: N, S, E, W and the long LH and LV.
    set routing {^([NSEW][NSEWLR]?[0-9]+.*BEG|L[HV])}
    set pip {^([^/]+)/[^.]+\.(.+?)(?:<<)?->+(.+)$}
    set crossings {}
    foreach tile [get_tiles] {
        set sites [get_sites -quiet -of_objects $tile]
        set type [get_property TYPE $tile]
        foreach site $sites { set tile_of($site) $tile }
        if {[regexp {^INT(_[LR])?$} $type]} { lappend crossings $tile }
        puts $out "tile\t[get_property GRID_POINT_X $tile]\t[get_property GRID_POINT_Y $tile]\t$type\t$tile\t[join $sites { }]"
    }
    # What a tile can take: two neighbours, as the left and the right one differ.
    set middle [expr {[llength $crossings] / 2}]
    foreach tile [lrange $crossings $middle [expr {$middle + 1}]] {
        set wires {}
        foreach p [get_pips -quiet -of_objects $tile] {
            if {[regexp $pip $p -> in from wire] && [regexp $routing $wire]} { lappend wires $wire }
        }
        puts $out "starts\t[join [lsort -unique $wires] \t]"
    }
    foreach cell [get_cells -quiet -hierarchical -filter {!IS_PRIMITIVE}] {
        puts $out "module\t$cell\t[get_property -quiet REF_NAME $cell]"
    }
    set cells 0
    foreach cell [get_cells -quiet -hierarchical -filter {IS_PRIMITIVE}] {
        set site [get_property -quiet LOC $cell]
        if {$site eq "" || ![info exists tile_of($site)]} continue
        puts $out "cell\t$cell\t$tile_of($site)\t$site\t[get_property -quiet BEL $cell]\t[get_property -quiet REF_NAME $cell]\t[get_property -quiet FILE_NAME $cell]\t[get_property -quiet LINE_NUMBER $cell]"
        incr cells
    }
    # (A net's segment at the top of its hierarchy has all of its routing.)
    foreach net [get_nets -quiet -hierarchical -top_net_of_hierarchical_group] {
        foreach p [get_pips -quiet -of_objects $net] {
            if {[regexp $pip $p -> in from wire] && [regexp $routing $wire]} { lappend taken($in) $wire }
        }
    }
    foreach tile [lsort [array names taken]] { puts $out "route\t$tile\t[join [lsort -unique $taken($tile)] \t]" }
    close $out
    file rename -force $to.part $to
    return "$cells cells"
}
)tcl";
}

FpWire floorplan_wire(std::string_view n) {
    if (n.size() < 2) return FpWire::kNot;
    // Lattice iCE40, as Project IceStorm names them: sp4_h_r_12, sp12_v_b_3.
    if (n.starts_with("sp4_h") || n.starts_with("sp12_h")) return FpWire::kAcross;
    if (n.starts_with("sp4_v") || n.starts_with("sp12_v")) return FpWire::kUp;
    // Lattice ECP5, MachXO and Nexus, as Projects Trellis and Oxide do: H02W0701, V06S0103.
    if ((n[0] == 'H' || n[0] == 'V') && n.size() > 3 && digit(n[1]) && digit(n[2])) return n[0] == 'H' ? FpWire::kAcross : FpWire::kUp;
    // AMD: EE4BEG2, WR1BEG_S0, NE6BEG0 (one that turns: by the way it starts), LH12, LV_L0; UltraScale's EE4_W_BEG3.
    if (n.starts_with("LH")) return FpWire::kAcross;
    if (n.starts_with("LV")) return FpWire::kUp;
    const size_t d = digit(n[1]) ? 1 : n.size() > 2 && std::string_view("NSEWLR").find(n[1]) != std::string_view::npos && digit(n[2]) ? 2 : 0;
    if (d && n.find("BEG") != std::string_view::npos) {
        if (n[0] == 'E' || n[0] == 'W') return FpWire::kAcross;
        if (n[0] == 'N' || n[0] == 'S') return FpWire::kUp;
    }
    return FpWire::kNot;
}

void floorplan_finish(Floorplan* plan, std::vector<std::pair<std::string, std::string>> modules, char sep, const std::vector<std::string>* in) {
    Floorplan& p = *plan;
    // The modules, each after the one it is in (a path's parents made where they were not named).
    std::map<std::string, u32, std::less<>> known;
    p.modules = {FpModule{}};
    p.modules[0].type = p.design;
    std::ranges::sort(modules);
    auto module_of = [&](auto& self, const std::string& path) -> u32 {
        if (const auto it = known.find(path); it != known.end()) return it->second;
        const size_t cut = path.rfind(sep);
        const u32 parent = cut == std::string::npos ? 0 : self(self, path.substr(0, cut));
        FpModule m;
        m.path = path;
        std::ranges::replace(m.path, sep, '.');
        m.parent = parent, m.depth = p.modules[parent].depth + 1;
        p.modules.push_back(std::move(m));
        return known[path] = static_cast<u32>(p.modules.size() - 1);
    };
    for (auto& [path, type] : modules)
        if (!path.empty()) p.modules[module_of(module_of, path)].type = std::move(type);
    // Each cell's: the longest start of its name that is one.
    std::map<std::string, u32, std::less<>> numbers[kFpKinds];  // (as slots)
    for (size_t i = 0; i < p.cells.size(); ++i) {
        FpCell& c = p.cells[i];
        c.module = 0;
        if (in && !(*in)[i].empty()) c.module = module_of(module_of, (*in)[i]);
        for (size_t cut = c.name.rfind(sep); !in && cut != std::string::npos && cut > 0; cut = c.name.rfind(sep, cut - 1))
            if (const auto it = known.find(std::string_view(c.name).substr(0, cut)); it != known.end()) {
                c.module = it->second;
                break;
            }
        p.ports += c.port;
        for (u32 m = c.module; !c.port; m = p.modules[m].parent) {
            ++p.modules[m].cells;
            if (!m) break;
        }
        p.by_name[c.name] = static_cast<u32>(i);
        p.tiles[c.tile].cells.push_back(static_cast<u32>(i));
        numbers[static_cast<size_t>(p.tiles[c.tile].kind)][c.bel] = 0;
    }
    for (size_t k = 0; k < std::size(p.slots); ++k) {
        u32 n = 0;
        for (auto& [bel, number] : numbers[k]) number = n++;
        p.slots[k] = std::max({p.slots[k], n, 1u});
    }
    for (FpCell& c : p.cells) c.slot = numbers[static_cast<size_t>(p.tiles[c.tile].kind)][c.bel];
    for (FpTile& t : p.tiles) std::ranges::sort(t.cells, {}, [&](u32 c) { return p.cells[c].slot; });
    if (!p.most_known)
        for (const FpTile& t : p.tiles) p.most_across = std::max<u32>(p.most_across, t.across), p.most_up = std::max<u32>(p.most_up, t.up);
}

u32 floorplan_routing_tile(const Floorplan& p, u32 tile) {
    if (tile >= p.tiles.size()) return kFpNone;
    if (p.own_routing) return tile;
    if (p.tiles[tile].owner != kFpNone) tile = p.tiles[tile].owner;
    // (Where some tiles are for routing alone, the rest have none of their own.)
    const FpTile& t = p.tiles[tile];
    if (t.across || t.up || t.kind == FpKind::kRouting) return tile;
    const u32 x = p.tile_x(tile), y = p.tile_y(tile);
    for (u32 d = 1; d <= 3; ++d)
        for (const u32 nx : {x - d, x + d})
            if (nx < p.w && p.tiles[p.at(nx, y)].kind == FpKind::kRouting) return p.at(nx, y);
    return t.kind == FpKind::kNone ? kFpNone : tile;
}

double floorplan_full(const Floorplan& p, u32 tile, FpShow what) {
    const u32 r = floorplan_routing_tile(p, tile);
    if (r == kFpNone) return 0;
    const FpTile& t = p.tiles[r];
    const u32 across_of = t.across_of ? t.across_of : p.most_across, up_of = t.up_of ? t.up_of : p.most_up;
    double across = across_of ? static_cast<double>(t.across) / across_of : 0, up = up_of ? static_cast<double>(t.up) / up_of : 0;
    if (t.over) across = std::max(across, 1 + static_cast<double>(t.over) / std::max(1u, across_of)), up = std::max(up, 1 + static_cast<double>(t.over) / std::max(1u, up_of));
    return what == FpShow::kAcross ? across : what == FpShow::kUp ? up : std::max(across, up);
}

std::vector<u32> floorplan_fullest(const Floorplan& p, FpShow what, size_t most) {
    std::vector<std::pair<double, u32>> by;
    for (u32 t = 0; t < p.tiles.size(); ++t)
        if (p.tiles[t].across || p.tiles[t].up || p.tiles[t].over)
            if (const double f = floorplan_full(p, t, what); f > 0) by.emplace_back(-f, t);
    std::ranges::sort(by);
    std::vector<u32> out;
    for (size_t i = 0; i < by.size() && i < most; ++i) out.push_back(by[i].second);
    return out;
}

u32 floorplan_group_of(const Floorplan& p, u32 module, u32 depth) {
    while (p.modules[module].depth > depth) module = p.modules[module].parent;
    return module;
}

std::vector<FpGroup> floorplan_groups(const Floorplan& p, u32 depth) {
    std::vector<u32> n(p.modules.size());
    for (const FpCell& c : p.cells)
        if (!c.port) ++n[floorplan_group_of(p, c.module, depth)];
    std::vector<FpGroup> out;
    for (u32 m = 0; m < n.size(); ++m)
        if (n[m]) out.push_back({m, n[m]});
    std::ranges::stable_sort(out, [](const FpGroup& a, const FpGroup& b) { return a.cells > b.cells; });
    return out;
}

u32 floorplan_depth(const Floorplan& p) {
    u32 d = 0;
    for (const FpModule& m : p.modules)
        if (m.cells) d = std::max(d, m.depth);
    return d;
}

u32 floorplan_first_depth(const Floorplan& p) {
    const u32 deepest = floorplan_depth(p);
    for (u32 d = 1; d < deepest; ++d)
        if (const std::vector<FpGroup> g = floorplan_groups(p, d); g.size() > 1 && g[0].cells * 4 < floorplan_cells(p) * 3) return d;
    return std::max(deepest, 1u);
}

std::vector<u32> floorplan_path(const Floorplan& p, const TimingPath& path, u32* missing) {
    std::vector<u32> out;
    std::set<std::string> lost;
    auto take = [&](const std::string& pin) {
        if (pin.empty()) return;
        auto it = p.by_name.find(pin);
        if (it == p.by_name.end()) it = p.by_name.find(timing_cell(pin));
        if (it == p.by_name.end()) it = p.by_name.find(pin.substr(0, pin.rfind('/')));
        if (it == p.by_name.end()) lost.insert(timing_cell(pin));
        else if (out.empty() || out.back() != it->second) out.push_back(it->second);
    };
    take(path.from);
    for (const TimingHop& h : path.hops)
        if (!h.net) take(h.name);
    take(path.to);
    if (missing) *missing = static_cast<u32>(lost.size());
    return out;
}

std::string floorplan_signal(const Floorplan& p, u32 cell) {
    const FpCell& c = p.cells[cell];
    if (c.near.empty()) return {};
    const std::string& in = p.modules[c.module].path;
    return in.empty() ? c.near : in + "." + c.near;
}

u32 floorplan_next(const Floorplan& p, u32 tile, int dx, int dy) {
    if (tile >= p.tiles.size()) return kFpNone;
    const int x = static_cast<int>(p.tile_x(tile)), y = static_cast<int>(p.tile_y(tile)), down = p.y_up ? -1 : 1;
    u32 best = kFpNone;
    int cost = 0;
    for (u32 t = 0; t < p.tiles.size(); ++t) {
        if (p.tiles[t].cells.empty()) continue;
        const int ox = static_cast<int>(p.tile_x(t)) - x, oy = (static_cast<int>(p.tile_y(t)) - y) * down;
        const int along = ox * dx + oy * dy, aside = std::abs(ox * dy) + std::abs(oy * dx);
        if (along <= 0 || aside > along) continue;
        const int c = along + 3 * aside;
        if (best == kFpNone || c < cost) best = t, cost = c;
    }
    return best;
}

u32 floorplan_find(const Floorplan& p, std::string_view what, u32 from) {
    const std::string want = str_lower(what);
    const size_t n = p.cells.size();
    if (want.empty()) return kFpNone;
    for (size_t k = 0; k < n; ++k) {
        const size_t i = from == kFpNone ? k : (from + 1 + k) % n;
        if (str_lower(p.cells[i].name).find(want) != std::string::npos || str_lower(p.modules[p.cells[i].module].path).find(want) != std::string::npos) return static_cast<u32>(i);
    }
    return kFpNone;
}

namespace {

std::string place_words(const Floorplan& p, u32 tile) {
    return !p.tiles[tile].name.empty() ? p.tiles[tile].name : "X" + std::to_string(p.tile_x(tile)) + "/Y" + std::to_string(p.tile_y(tile));
}

}  // namespace

std::string floorplan_cell_words(const Floorplan& p, u32 cell) {
    const FpCell& c = p.cells[cell];
    const FpModule& m = p.modules[c.module];
    // (Its name as its module has it.)
    std::string name = !m.path.empty() && c.name.size() > m.path.size() + 1 ? c.name.substr(m.path.size() + 1) : c.name;
    if (name.size() > 44) name = name.substr(0, 26) + "\xE2\x80\xA6" + name.substr(name.size() - 15);
    std::string out = name + " \xC2\xB7 " + (m.path.empty() ? std::string("top") : m.path) + (m.path.empty() || m.type.empty() ? "" : " (" + m.type + ")") + (c.guessed ? " (by what it feeds)" : "");
    if (!c.file.empty()) out += " \xC2\xB7 " + std::string(path_base(c.file)) + ":" + std::to_string(c.line) + (c.near.empty() ? "" : " (its signal " + c.near + ")");
    else if (!c.near.empty()) out += " \xC2\xB7 its signal " + c.near;
    out += " \xC2\xB7 " + c.type + " \xC2\xB7 " + place_words(p, c.tile) + (c.bel.empty() ? "" : " " + c.bel);
    return out;
}

std::string floorplan_tile_words(const Floorplan& p, u32 tile, FpShow what) {
    const u32 r = floorplan_routing_tile(p, tile);
    std::string out = place_words(p, r == kFpNone ? tile : r);
    if (r == kFpNone) return out + " \xC2\xB7 no routing";
    const FpTile& t = p.tiles[r];
    auto say = [&](u32 n, u32 most, const char* way) {
        out += " \xC2\xB7 " + std::to_string(n) + (p.most_known ? " of " : " wires, the most is ") + std::to_string(most) + (p.most_known ? " wires" : "") + " " + way;
        if (most) out += " (" + std::to_string(static_cast<int>(std::lround(100.0 * n / most))) + "%)";
    };
    if (what != FpShow::kUp) say(t.across, t.across_of ? t.across_of : p.most_across, "across");
    if (what != FpShow::kAcross) say(t.up, t.up_of ? t.up_of : p.most_up, "up and down");
    if (t.over) out += " \xC2\xB7 " + std::to_string(t.over) + (t.over == 1 ? " wire" : " wires") + " more than there is room for";
    // (Whose cells are there: what to move or make smaller.)
    std::map<u32, u32> of;
    for (const u32 c : p.tiles[tile].cells)
        if (!p.cells[c].port) ++of[p.cells[c].module];
    for (const auto& [m, n] : of) out += " \xC2\xB7 " + (p.modules[m].path.empty() ? std::string("top") : p.modules[m].path) + " " + std::to_string(n) + (n == 1 ? " cell" : " cells");
    return out;
}

}  // namespace blit

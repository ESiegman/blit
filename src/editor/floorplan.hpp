#pragma once
// Where an FPGA design landed on its chip: one device format, whatever
// placed and routed it. A Floorplan is a grid of tiles (what each is, and
// how many of its routing wires are taken, across and up), the cells placed
// in them, each with its module and its place in the sources, and the
// modules. floorplan_read reads one from what a tool wrote; a tool is a row
// of floorplan_formats():
//   - nextpnr's design (--write FILE.json: each cell's NEXTPNR_BEL, each
//     net's ROUTING; floorplannextpnr.cpp), for every family it knows. The
//     size of the chip and its columns are a row of kDevices there; one with
//     no row is as large as what is placed on it;
//   - blit's own text (.floorplan), a line a thing, its fields parted by
//     tabs, for a tool that can be made to write it: Vivado does, by the Tcl
//     in floorplan_vivado_tcl(). Its lines:
//       blit-floorplan 1
//       tool, device, design    a NAME each
//       up 0|1                  whether y counts up the chip (0: down)
//       tile X Y TYPE NAME [SITE...]  the sites in it, by a space
//       starts WIRE...          every routing wire one tile starts (the most
//                               of those lines is what a tile can take)
//       module NAME TYPE
//       cell NAME TILE SITE BEL TYPE [FILE LINE]
//       route TILE WIRE...      its routing wires taken, by the tool's names
// Drawn by floorplandraw.cpp. Knows no window.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

struct TimingPath;  // (timingpaths.hpp)

enum class FpKind : u8 { kNone, kLogic, kRam, kDsp, kIo, kRouting, kOther };
std::string_view floorplan_kind(FpKind k);  // "logic", "block RAM", "DSP"...

constexpr u32 kFpNone = ~0u;

struct FpTile {
    FpKind kind = FpKind::kNone;
    u8 tall = 1;             // the rows it takes (a block RAM's five), its own the last of them down the screen
    u32 owner = kFpNone;     // the tile whose place this is a part of (a tall one's), or none
    u16 across = 0, up = 0;  // its routing wires taken
    std::string name;        // the tool's ("CLBLL_L_X2Y0"; "": by its place)
    std::vector<u32> cells;  // in it, by their place in it
};

struct FpCell {
    std::string name, type, bel;  // bel: its place in its tile ("lc3", "SLICE_X0Y0/A6LUT")
    u32 tile = 0;
    u32 module = 0;
    u32 slot = 0;         // that place's number, among those its kind of tile has
    std::string file;     // its source ("": not said)
    u32 line = 0, col = 0;  // from 1
    std::string near;     // the signal that place is of, where the tool gives the cell none of its own (with no file: where its declaration is, if found)
};

struct FpModule {
    std::string path;    // "u_fir.u_mac0", or "" (the top)
    std::string type;    // "mac" ("": not said)
    u32 parent = 0, depth = 0;
    u32 cells = 0;       // with those of the modules in it
};

struct Floorplan {
    std::string tool, device, design;
    u32 w = 0, h = 0;
    bool y_up = false;    // y counts up the chip
    u32 most_across = 0, most_up = 0;  // the routing wires a tile starts (known), or the most any tile has taken
    bool most_known = false;
    bool routed = false;
    std::vector<FpTile> tiles;      // w * h, a row after another
    std::vector<FpCell> cells;
    std::vector<FpModule> modules;  // [0] the top
    u32 slots[8] = {};              // the places a tile of each kind has
    std::unordered_map<std::string, u32> by_name;  // a cell's name: its number

    u32 at(u32 x, u32 y) const { return y * w + x; }
    u32 tile_x(u32 t) const { return t % w; }
    u32 tile_y(u32 t) const { return t / w; }
};

struct FloorplanFormat {
    std::string_view name;       // "nextpnr"
    std::string_view extension;  // of the files it may be in
    bool (*is)(std::string_view text);  // (from the text's start, 64 KB of it at least)
    bool (*read)(std::string_view text, Floorplan* out, std::string* why);
};
const std::vector<FloorplanFormat>& floorplan_formats();
// Whether a file may have one, by its name and its start.
bool floorplan_file(std::string_view path, std::string_view text);
bool floorplan_read(std::string_view text, Floorplan* out, std::string* why);

// The Tcl that has Vivado write its open design as blit's own text: it
// makes the command `blit_floorplan FILE`. For a session, or a build's own
// script after route_design.
std::string_view floorplan_vivado_tcl();

// For the readers: a tool's routing wire told apart by its name.
enum class FpWire : u8 { kNot, kAcross, kUp };
FpWire floorplan_wire(std::string_view name);
// The modules a plan has, and each cell's, from the paths known (each with
// its type; parted by `sep`), once its cells and tiles are in it; places
// numbered, tiles' cells in order, the counts made.
void floorplan_finish(Floorplan* p, std::vector<std::pair<std::string, std::string>> modules, char sep);

// ---------------------------------------------------------------- asked of one

// How full of routing a tile is, 0 to 1 (more where a tile starts more than
// most): across, up, or the fuller of the two. A tile with no routing of
// its own (a 7-series logic column) has the nearest one's in its row.
enum class FpShow : u8 { kModules, kCongestion, kAcross, kUp };
double floorplan_full(const Floorplan& p, u32 tile, FpShow what);
u32 floorplan_routing_tile(const Floorplan& p, u32 tile);  // (the tile that is of; kFpNone: none near)

// The tiles by how full they are, the fullest first (only those with any routing taken).
std::vector<u32> floorplan_fullest(const Floorplan& p, FpShow what, size_t most);

// The modules to colour at a depth: each module no deeper than that which
// has cells its deeper ones do not show, by its cells, the most first.
struct FpGroup {
    u32 module = 0, cells = 0;
};
std::vector<FpGroup> floorplan_groups(const Floorplan& p, u32 depth);
u32 floorplan_group_of(const Floorplan& p, u32 module, u32 depth);  // (the module at that depth or above it)
u32 floorplan_depth(const Floorplan& p);                            // the deepest there is
u32 floorplan_first_depth(const Floorplan& p);                      // where one module is not nearly all of it

// A timing path's cells in their order, each once in a row; `missing`: how
// many of its cells are not in the plan (another build's).
std::vector<u32> floorplan_path(const Floorplan& p, const TimingPath& path, u32* missing);

// The nearest tile with cells from one, one way (dx, dy: a step on the
// screen, y down): kFpNone where there is none.
u32 floorplan_next(const Floorplan& p, u32 tile, int dx, int dy);

// The next cell after `from` (kFpNone: from the first) whose name or module has `what` in it, any case.
u32 floorplan_find(const Floorplan& p, std::string_view what, u32 from);

// In words, for the tab's bottom row: a cell (its module, type, place), a tile's routing.
std::string floorplan_cell_words(const Floorplan& p, u32 cell);
std::string floorplan_tile_words(const Floorplan& p, u32 tile, FpShow what);

}  // namespace blit

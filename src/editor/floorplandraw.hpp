#pragma once
// A floorplan drawn (floorplan.hpp has it): the chip's tiles, faint by what
// they are; the cells in them coloured by module, or each tile by how full
// its routing is; the cell chosen, a timing path from cell to cell; and
// beside it what the colours mean. Into pixels, with where the chip is in
// them, so that a click or a key finds the tile. Knows no window.
#include <string>
#include <vector>

#include "diagram.hpp"
#include "floorplan.hpp"
#include "raster.hpp"

namespace blit {

struct FloorplanShown {
    FpShow show = FpShow::kModules;
    u32 depth = 1;             // the modules coloured, no deeper than this
    u32 lit = kFpNone;         // only this module's cells (and those in it) in colour
    u32 tile = kFpNone;        // chosen, and the cell of it
    u32 cell = kFpNone;
    std::vector<u32> path;     // a timing path's cells
    std::string path_name;     // what the picture calls it
};

struct FloorplanStyle {
    const DiagramFont* font = nullptr;
    float size = 13;      // the text's size, points
    float density = 1;    // pixels to a point
    DiagramPalette palette;
};

// Where the chip is in the picture (points, from its top left).
struct FloorplanAt {
    float x = 0, y = 0, tile = 0;  // a tile's side
    float w = 0, h = 0;            // the picture
    float scale = 1;               // its pixels to a point
};

RasterImage floorplan_draw(const Floorplan& p, const FloorplanShown& shown, const FloorplanStyle& st, FloorplanAt* at);

// The tile at a point of the picture (points; kFpNone: beside the chip), and the cell of it there.
u32 floorplan_hit(const Floorplan& p, const FloorplanAt& at, float x, float y, u32* cell);
// The middle of a tile, or of a cell in it.
RasterPoint floorplan_middle(const Floorplan& p, const FloorplanAt& at, u32 tile, u32 cell = kFpNone);

// The colour of the module that is nth by its cells (the last, grey, for the rest).
constexpr size_t kFloorplanColours = 6;
DiagramColour floorplan_colour(size_t nth, bool dark);

}  // namespace blit

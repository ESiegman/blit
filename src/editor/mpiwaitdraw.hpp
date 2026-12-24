#pragma once
// Where the ranks of an MPI program waited (mpiwait.hpp), drawn: a row for
// each rank, a column for each step, as hot as the rank waited in it; the
// rank a step was held up by marked; beside it how much each waited in all;
// and over it what that comes to in words. Into pixels, with where the cells
// are in them, so that a click or a key finds one. Knows no window.
#include <string>
#include <utility>

#include "diagram.hpp"
#include "mpiwait.hpp"
#include "raster.hpp"

namespace blit {

constexpr size_t kNoCell = ~size_t{0};

struct MpiMapShown {
    std::string name;     // the command
    size_t rank = kNoCell, step = kNoCell;  // the cell chosen (a rank's place, a column)
    bool time = false;    // the colours are of time waited, not of its share of the step
};

struct MpiMapStyle {
    const DiagramFont* font = nullptr;
    float size = 13;      // the text's size, points
    float density = 1;    // pixels to a point
    DiagramPalette palette;
};

// Where the cells are in the picture (points, from its top left).
struct MpiMapAt {
    float x = 0, y = 0, cw = 0, ch = 0;
    size_t ranks = 0, steps = 0;
    float w = 0, h = 0;  // the picture
    float scale = 1;     // its pixels to a point
};

RasterImage mpi_map_draw(const MpiWaits& w, const MpiMap& m, const MpiMapShown& shown, const MpiMapStyle& st, MpiMapAt* at);
std::pair<size_t, size_t> mpi_map_hit(const MpiMapAt& at, float x, float y);  // rank, step (kNoCell: beside them)
RasterPoint mpi_map_middle(const MpiMapAt& at, size_t rank, size_t step);

}  // namespace blit

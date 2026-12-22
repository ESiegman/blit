#pragma once
// TeX's math drawn: a formula laid out as TeX lays it out (fractions,
// roots, matrices, integrals with their limits, aligned equations) and
// painted by raster.hpp, for the Markdown preview and for the hover over a
// formula in a file. MicroTeX (third_party/microtex) reads and lays it out,
// in the XITS Math font, which is in the program; all that is known of
// either is in mathdraw.cpp.
//
// What cannot be drawn (a command not known, a brace that closes nothing, a
// character the font has not) is said, and the formula is shown as Unicode
// text instead (md_math_text, markdown.hpp), as all math once was.
//
// Any thread may ask, one at a time (MicroTeX keeps state: a lock is held).
// The layout of a formula never depends on those before it: the commands
// that change MicroTeX's own state (\newcommand, \definecolor and the like)
// are not taken.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "raster.hpp"

namespace blit {

// A formula laid out, its size and shapes in ems (the text's size is 1),
// from where its baseline starts, y going down.
struct MathShape {
    struct Piece {
        RasterPath path;
        float stroke = 0;         // drawn as a line this wide (0: filled)
        bool rule = false;        // a level bar (a fraction's, a root's): `box` is all of it, put on whole pixels
        float box[4] = {};        // x, y, width, height
        bool own_colour = false;  // the formula's (\color{red}), not the text's
        float rgba[4] = {0, 0, 0, 1};
    };
    float width = 0, ascent = 0, descent = 0;
    std::vector<Piece> pieces;
};

// The formula `tex` (what is between the dollars) laid out: `display` as
// $$...$$ is, else as $...$ in a line of text. False with why in `why` when
// it cannot be drawn.
bool math_shape(std::string_view tex, bool display, MathShape* out, std::string* why);

// It painted into a picture: `em` pixels to an em, its baseline's start at
// (x, y), in the colour `ink` where it names none of its own.
void math_paint(const MathShape& shape, float em, float x, float y, const float ink[3], RasterImage* img);

// The formula as MicroTeX is given it: comments, \label and the stars of
// align* gone, names it knows otherwise put in its words, rows with no
// environment round them in one. False, with why, when it would not be
// drawn whatever MicroTeX makes of it: too long or too deeply nested, a
// brace, \left or \begin with no end, a command that is not taken.
bool math_tidy(std::string_view tex, std::string* out, std::string* why);

// A formula as a picture over a grid of cells, as the preview's text and a
// hover's are: where it goes, and its pixels.
struct MathLook {
    float em = 26;             // the text's size, in pixels
    int cell_w = 1, cell_h = 1, baseline = 0;  // a cell, and the text's baseline from its top
    float ink[3] = {0, 0, 0};
    u32 room = 0;              // at most this many columns (made smaller to fit, down to half; 0: as wide as it is)
};
struct MathPicture {
    std::vector<u8> rgba;
    int w = 0, h = 0;
    u32 cols = 0, rows = 0;    // the cells it takes
    u32 text_row = 0;          // the row of those that the line of text it is in is (0 for one on its own)
    int dx = 0, dy = 0;        // where its pixels start, from the first of those cells
};
// False, with why, when it cannot be drawn (math_shape), or not in that room.
bool math_picture(std::string_view tex, bool display, const MathLook& look, MathPicture* out, std::string* why);

}  // namespace blit

#pragma once
// A diagram saved as a picture of its own: an SVG of its shapes (its words
// as outlines, so that it looks the same where the font is not installed;
// a PNG of its pixels: pngwrite.hpp). Pure: the file's bytes, for its writer.
#include <string>

#include "diagram.hpp"

namespace blit {

// The drawing over the palette's background, a unit to a point.
std::string svg_text(const Drawing& d, const DiagramFont& font, const DiagramPalette& pal);

// A shape's outline as an SVG path's `d`, each number times `scale`.
std::string svg_path(const RasterPath& p, float scale = 1);

}  // namespace blit

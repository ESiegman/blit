#pragma once
// A diagram saved as a picture of its own: a PNG of its pixels, or an SVG
// of its shapes (its words as outlines, so that it looks the same where the
// font is not installed). Pure: the file's bytes, for its writer.
#include <string>

#include "diagram.hpp"

namespace blit {

// RGBA pixels, rows from the top, as a PNG's bytes (8 bits a channel; no
// alpha channel where every pixel is opaque). "": it could not be packed.
std::string png_bytes(const u8* rgba, int w, int h);
// The drawing over the palette's background, a unit to a point.
std::string svg_text(const Drawing& d, const DiagramFont& font, const DiagramPalette& pal);

}  // namespace blit

#pragma once
// Pixels written as a PNG (a pasted picture that came as a TIFF or a BMP,
// a diagram saved), and packed the way a PNG packs them, which a PDF's pictures are too
// (pdfwrite.cpp). zlib does the packing.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// Deflated as zlib has it ("" if it could not be).
std::string zlib_pack(std::string_view bytes);
// Rows of `channels` bytes a pixel, each with PNG's filter that suits it
// best in front, to be packed.
std::string png_rows(const u8* px, int w, int h, int channels);
// Pictures are read with their colours multiplied by their alpha
// (picture.h): as they are without that, `channels` 3 (no alpha: over
// white, if some is see-through) or 4.
std::vector<u8> picture_plain(const u8* rgba, int w, int h, int channels);
bool picture_clear(const u8* rgba, int w, int h);  // some of it is see-through
// A picture's file, from pixels as picture.h reads them (no alpha in it if
// all are opaque; "" if it could not be packed).
std::string png_write(const u8* rgba, int w, int h);
// The same of pixels with their colours as they are, `channels` 3 or 4 bytes each.
std::string png_write_plain(const u8* px, int w, int h, int channels);

}  // namespace blit

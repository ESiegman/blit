#pragma once
// A picture's own pixels, for the value of the one under the mouse in its
// tab's bottom row (imagetabs.cpp reads them on a thread, the first time the
// mouse is over it): as the file has them, not the smaller copy the GPU may
// have, nor multiplied by alpha.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PicturePixels {
    int w = 0, h = 0;            // as read: the picture's own size, or smaller (more than 64 million pixels; an animation too large to keep whole)
    int full_w = 0, full_h = 0;  // the picture's own
    int frames = 1;              // an animation's, one after another
    bool multiplied = false;     // the colours are multiplied by alpha, and divided again when asked for
    std::vector<u8> rgba;        // w * h * frames of 4 bytes
};

// The pixels of the picture in these bytes, whose own size is full_w by
// full_h: an animation's frames (`frames`: it has some), a PNG's by blit's
// own reader (exact where it is see-through), any other as the system reads it.
bool picture_pixels(std::string_view bytes, int full_w, int full_h, bool frames, PicturePixels* out, std::string* why);

// "12,40  R 255  G 128  B 0  A 255" of a pixel (x, y) of the picture's own,
// in a frame; "" outside it.
std::string picture_pixel(const PicturePixels& p, int x, int y, int frame);
// The same of pixels that are kept elsewhere, their colours multiplied by alpha (a picture blit made).
std::string picture_pixel_of(const u8* rgba, int w, int h, int x, int y);

}  // namespace blit

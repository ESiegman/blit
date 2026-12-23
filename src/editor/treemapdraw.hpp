#pragma once
// A drawing made into a picture tab's pixels, and a treemap as a drawing:
// boxes already laid out (a feature's own model does that) with their
// names and amounts where they fit. The firmware's sizes (appsize.cpp) and
// an FPGA design's modules (appfpgause.cpp) are drawn by it. Knows no
// window; on a worker.
#include <string>
#include <string_view>
#include <vector>

#include "diagram.hpp"

namespace blit {

// What a picture is drawn with: the tab's font and its size in points, the
// pixels to a point, and the theme's colours.
struct PictureStyle {
    const DiagramFont* font = nullptr;
    float size = 13;
    float density = 1;
    DiagramPalette palette;
};

struct Picture {
    int w = 0, h = 0;
    std::vector<u8> rgba;
};
// Over the theme's background, so every pixel is opaque; no side over 4096.
Picture drawing_picture(const Drawing& d, const PictureStyle& s);

struct TreemapBox {
    enum Change : u8 { kPlain, kSame, kGrew, kShrank };
    float x = 0, y = 0, w = 0, h = 0;
    int level = 1;        // 1 or 2 (in a box of level 1 given before it)
    bool nested = false;  // boxes are drawn in it: its label goes at its top
    u8 change = kPlain;   // set against another build: coloured by this, else each level 1 box its own colour
    float by = 0;         // (how much of it changed, 0 to 1: how strong the colour is)
    std::string name, amount;
};
// The boxes under a heading, in a w x h area.
Drawing treemap_draw(std::string_view heading, const std::vector<TreemapBox>& boxes, float w, float h, const PictureStyle& s);

// Text cut to fit in `room` points, "…" at its end; "" where not even a letter does.
std::string text_to_fit(std::string text, float size, float room, bool bold, const DiagramFont& font);

}  // namespace blit

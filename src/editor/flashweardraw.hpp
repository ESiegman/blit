#pragma once
// A flash's wear drawn (flashwear.hpp has it): its sectors in rows, by
// address, each as dark as it is worn, with a letter for what it is used
// for; beside it what the colours and letters mean. Into pixels, with where
// the sectors are in them, so that a click or a key finds one. Knows no window.
#include <string>

#include "diagram.hpp"
#include "flashwear.hpp"
#include "raster.hpp"

namespace blit {

constexpr size_t kNoSector = ~size_t{0};

struct FlashWearShown {
    std::string name;         // what was read: "storage (0x110000)"
    size_t sector = kNoSector;  // chosen
    bool of_life = false;     // the colours are of a sector's rated life, not of the most worn one
    u64 rated = 100000;
    u64 base = 0;             // where the first sector is in the flash
};

struct FlashWearStyle {
    const DiagramFont* font = nullptr;
    float size = 13;      // the text's size, points
    float density = 1;    // pixels to a point
    DiagramPalette palette;
};

// Where the sectors are in the picture (points, from its top left).
struct FlashWearAt {
    float x = 0, y = 0, cell = 0;
    size_t cols = 1;
    float w = 0, h = 0;  // the picture
    float scale = 1;     // its pixels to a point
};

size_t flash_wear_columns(size_t sectors);
RasterImage flash_wear_draw(const FlashWear& w, const FlashWearShown& shown, const FlashWearStyle& st, FlashWearAt* at);
size_t flash_wear_hit(const FlashWear& w, const FlashWearAt& at, float x, float y);  // (kNoSector: beside them)
RasterPoint flash_wear_middle(const FlashWearAt& at, size_t sector);

}  // namespace blit

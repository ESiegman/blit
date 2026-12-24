#pragma once
// A heap's map laid out and drawn (heapdraw.cpp): each arena under its name
// as rows of memory, a row as many bytes as the one above it, so that an
// address is found as in a hex dump; what is held in the colour of who
// holds it, or of how long it has been held; holes left dark. Pure; painted
// by src/app/appheapmap.cpp.
#include <array>
#include <map>
#include <string>
#include <vector>

#include "common.hpp"
#include "heapmap.hpp"

namespace blit {

// The colours of those who hold the most, each its own for as long as the
// map is open; those that grow are red, the rest grey.
class HeapInks {
public:
    using Rgb = std::array<float, 3>;
    void take(const HeapView& v);
    Rgb of(const HeapView& v, u32 group, bool dark) const;

private:
    std::map<std::string, size_t, std::less<>> slots_;
};

struct HeapAsk {
    int w = 0, h = 0;      // the room (pixels)
    int label = 0;         // an arena's name's height
    int px = 1;            // a line's thickness
    int zoom = 0;          // so many times twice as close as all of it in the room
    bool ages = false;     // coloured by how long they are held
    bool dark = true;
    i64 picked = -1;       // the group lit, the rest dimmed
    HeapInks::Rgb hole{};  // what a hole is drawn in
};

// Where an arena's rows are, from the map's top.
struct HeapStrip {
    size_t arena = 0;
    int y = 0;             // its first row's (its name is above it)
    int rows = 0;
    u64 bytes = 0;         // what it covers: its memory; `apart`, its blocks end to end
    double row_bytes = 1;
    std::vector<u64> ends; // (apart: where each block ends)
};
struct HeapLayout {
    std::vector<HeapStrip> strips;
    int row = 0;           // a row's height
    int height = 0;        // all of it, which may be more than the room
    u64 row_bytes = 0;     // the bytes a row has, but for blocks apart
};
HeapLayout heap_layout(const HeapView& v, const HeapAsk& ask);

// The map from `top` pixels down on, w x h, RGBA (nothing where there is no memory).
std::vector<u8> heap_draw(const HeapView& v, const HeapLayout& l, const HeapAsk& ask, const HeapInks& inks, int top);

// What is at a pixel of the map (y from the map's top): false, no memory.
bool heap_hit(const HeapView& v, const HeapLayout& l, int w, int x, int y, HeapSpot* out);

// Where a stretch of an arena is, row by row (a block's outline).
struct HeapRect {
    int x = 0, y = 0, w = 0, h = 0;
};
std::vector<HeapRect> heap_rects(const HeapView& v, const HeapLayout& l, int w, u64 lo, u64 hi);

// What each colour of the ages stands for: 0 just handed out, 1 as old as the heap.
float heap_age(const HeapView& v, u64 born);
u64 heap_age_ms(const HeapView& v, float age);

}  // namespace blit

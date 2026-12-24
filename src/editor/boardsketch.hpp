#pragma once
// A circuit board as it is drawn, on a sheet of its schematic or as its
// layout, one model for both: shapes in millimetres, each knowing the net,
// the part and the pin it is of (kicad.cpp and kicadpcb.cpp make them from
// KiCad's files; another tool's reader only has to). Here they are painted,
// a net or a part lit and the rest faint, and what is under a point found.
// Knows no file format and no window.
#include <string>
#include <utility>
#include <vector>

#include "diagram.hpp"
#include "raster.hpp"

namespace blit {

// What a shape is, in the order they are painted: a layout's, then a sheet's.
enum class SketchInk : u8 { kZone, kBack, kInner, kFront, kVia, kHole, kSilk, kEdge, kSheet, kBody, kPin, kWire, kLabel };

struct SketchShape {
    SketchInk ink = SketchInk::kWire;
    bool area = false;             // filled (else a line, `width` wide)
    float width = 0;               // (0: a hair)
    std::vector<RasterPoint> pts;  // millimetres, y down; a text's one point
    std::string text;
    float size = 0, angle = 0;     // the text's: its height, turned (degrees, anticlockwise)
    u8 align = 0;                  // 0 from the point, 1 centred on it, 2 ending at it
    i32 net = -1, part = -1;       // (indices below)
    std::string pin;               // a pad's or a pin's number
};

using SketchPin = std::pair<std::string, std::string>;  // a part's name and its pin's number

struct SketchNet {
    std::string name;
    std::vector<SketchPin> pins;  // those drawn here
};

struct BoardSketch {
    std::string name;    // "Board", or the sheet's ("/", "/sensor/")
    bool layout = false;
    std::vector<SketchNet> nets;
    std::vector<std::string> parts;  // by reference
    std::vector<SketchShape> shapes;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // what they take up (sketch_bounds)
};
void sketch_bounds(BoardSketch* s);

// What is chosen: a net; a part; a pin of a part (and its net); or nothing.
struct BoardPick {
    std::string net, part, pin;
    bool empty() const { return net.empty() && part.empty(); }
    bool operator==(const BoardPick&) const = default;
};

struct SketchShown {
    BoardPick pick;
    std::vector<SketchPin> pins;  // all the net's: a sheet that has another name for it finds it by them
    bool around = false;          // only the part of the drawing round what is lit
    std::string heading;          // over it: what is lit, in words
};

struct SketchStyle {
    const DiagramFont* font = nullptr;
    float size = 13;    // the text's size, points
    float density = 1;  // pixels to a point
    DiagramPalette palette;
};

// Where the drawing is in the picture: a millimetre point (x, y) is at
// (dx + x * mm, dy + y * mm) points; the picture's size, and its pixels to a point.
struct SketchAt {
    float dx = 0, dy = 0, mm = 1;
    float w = 0, h = 0, scale = 1;
};

// The nets (by index) that are the one chosen: of that name, or with one of its pins.
std::vector<bool> sketch_lit(const BoardSketch& s, const SketchShown& shown);
// Whether what is chosen is drawn here at all.
bool sketch_has(const BoardSketch& s, const SketchShown& shown);

RasterImage sketch_draw(const BoardSketch& s, const SketchShown& shown, const SketchStyle& st, SketchAt* at);

// What is at a point of the picture (points): a pad or a pin before a track
// or a wire, that before a part's body (the smallest there), a filled zone last.
BoardPick sketch_hit(const BoardSketch& s, const SketchAt& at, float x, float y);
// The middle of a part, of its pin, or of a net's first line (false: not drawn here), in points.
bool sketch_middle(const BoardSketch& s, const SketchAt& at, const SketchShown& shown, RasterPoint* out);

// Curves as points, for the readers: an arc through three points, a circle.
void sketch_arc(std::vector<RasterPoint>* out, RasterPoint a, RasterPoint mid, RasterPoint b);
std::vector<RasterPoint> sketch_circle(RasterPoint c, float r);

}  // namespace blit

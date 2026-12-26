#pragma once
// A module of a yosys netlist (netlist.hpp) as a schematic: its ports, its
// cells drawn as symbols (gates, multiplexers, flip-flops with a clock
// wedge, operators, submodules as boxes with their pins), constants as
// their value at the pin they drive, and its nets as wires from the pin that
// drives them to each pin they drive, a part of a bus labelled with its
// bits ([7:4]). Clocks, resets and nets that drive many pins (more than
// stub_fanout) are not wired: a stub with the net's name at each pin.
// Laid out left to right in layers by blit's layered engine
// (diagram_layered), the module's inputs in a column at the left and its
// outputs in one at the right; each wire finds its way across and down
// between the boxes and the words beside them, off every other net's
// wires (it may cross one, never run along it), a net's wires sharing
// what they can of their way (a dot where one branches off). Drawn as a
// Drawing (diagram.hpp), so it is painted as the Markdown preview's
// pictures are.
#include <string>
#include <vector>

#include "common.hpp"
#include "diagram.hpp"
#include "netlist.hpp"

namespace blit {

struct SchPin {
    std::string name;
    u32 width = 1;
    bool out = false;
    float x = 0, y = 0;  // laid out: where wires meet it
    // What comes to an in pin from several places (parts of a bus from
    // different drivers, constants between them) has a row each, the most
    // significant at the top: how many, and how far apart they are laid out.
    u32 rows = 1;
    float step = 0;
    bool under = false;  // met from below (a multiplexer's select)
};

struct SchNode {
    enum Kind : u8 { kIn, kOut, kInOut, kCell, kSub, kConst } kind = kCell;
    enum Sym : u8 { kBox, kAnd, kOr, kXor, kNot, kBuf, kMux, kFlop, kOp, kPort, kValue } sym = kBox;
    std::string label;  // drawn in it ("+", "==", "DFF", a submodule's module)
    std::string name;   // its instance's or port's name ("" for yosys's own)
    std::string type;   // its cell's type ("$add"), or the submodule's module
    std::string src;
    bool invert = false;  // (a bubble at its output: NAND, NOR, XNOR)
    i64 index = -1;       // its cell or port in the module
    std::vector<SchPin> ins, outs;
    float x = 0, y = 0, w = 0, h = 0;  // laid out: its top left and size (points)
    i32 on_path = -1;     // its place on the path to be shown (set once built; a wire from one place to the next is lit)
};

struct SchWire {
    int from = 0, from_pin = 0, to = 0, to_pin = 0;
    int to_row = 0;     // its row of the pin it drives
    std::string net;    // the net's name, where it has one
    u32 width = 1;
    std::string slice;  // the bits of the driver's pin it takes, where not all of them ("[7:4]")
    std::vector<DiagramVec> pts;  // laid out
    // A part of a bus leaves it at a ripper: a corner cut at 45 degrees
    // where the wire turns off the bus (or off its driver's pin, where it is
    // the bus's only wire). pts[ripper] to pts[ripper + 1] is that cut: the
    // bus's width before it, the part's after (-1: none). Where the part
    // goes on straight from the bus to its pin, the two are the one point
    // where it narrows.
    int ripper = -1;
    u32 bus = 0;  // (the bus's width: its driver's pin's)
};

struct SchStub {
    int node = 0, pin = 0;
    bool out = false;
    std::string net;       // the net's name, or a constant's value (8'h55)
    bool value = false;    // a constant driven into the pin
    int row = 0;           // its row of the pin
    bool over = false;     // an out pin's that has wires too (only some of its bits are stubs): said over them
};

// Words beside a pin, where they were laid out (wires keep off them): a
// stub's net or constant, a bus's width or part.
struct SchLabel {
    std::string text;
    float x = 0, y = 0;  // its baseline: its left end, or its right (align 2)
    float size = 0;
    u8 align = 0;
    bool value = false;
};

struct SchOptions {
    u32 stub_fanout = 16;  // a net that drives more pins than this is drawn as stubs
    // Only these of the module's cells (by their index; null: all), as a
    // gate view's cone: the ports wired to them, and at a pin fed from a
    // cell left out, a stub with the net's name and an ellipsis.
    const std::vector<bool>* cells = nullptr;
};

struct Schematic {
    std::string module, shown;
    std::vector<SchNode> nodes;
    std::vector<SchWire> wires;
    std::vector<SchStub> stubs;
    std::vector<DiagramVec> dots;  // where a wire branches off a trunk
    std::vector<SchLabel> labels;
    std::vector<std::pair<DiagramVec, DiagramVec>> ticks;  // each stub's short line from its pin
    float w = 0, h = 0;
    std::string note;  // (what could not be shown as it is, said beside it)
};

// A gate view's cone: the cells of the module within `depth` levels of
// fan-in back from the bits `roots` (the cells driving them are the
// first level).
std::vector<bool> schematic_cone(const NlModule& m, const std::vector<i64>& roots, u32 depth);
// One level more of a cone behind one of its cells: what drives its inputs.
void schematic_cone_behind(const NlModule& m, size_t cell, std::vector<bool>* cone);

// The module as nodes and wires, laid out for a style (its font and size).
// False with *why when it is too large to lay out, or asked to stop.
bool schematic_build(const Netlist& nl, const NlModule& m, const SchOptions& opt, const DiagramStyle& style, Schematic* out, std::string* why);
// Drawn, a node lit (-1: none).
void schematic_draw(const Schematic& s, const DiagramStyle& style, int lit, Drawing* out);
// How its points are its picture's pixels: schematic_draw's margin around
// it, at a display's density, no side of it over `side` pixels.
struct SchPlace {
    float margin = 0, scale = 1, density = 1;
};
SchPlace schematic_place(const Schematic& s, float size, float density, float side);
// The node at a point (points), or -1.
int schematic_hit(const Schematic& s, float x, float y);
// The node nearest to `from` the way (dx, dy) points (h j k l), or -1.
int schematic_step(const Schematic& s, int from, int dx, int dy);
// (Tests.) Each node with its pins, each wire, each stub, a line each.
std::string schematic_dump(const Schematic& s);

}  // namespace blit

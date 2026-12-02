#pragma once
// A module of a yosys netlist (netlist.hpp) as a schematic: its ports, its
// cells drawn as symbols (gates, multiplexers, flip-flops with a clock
// wedge, operators, submodules as boxes with their pins), constants as
// their value at the pin they drive, and its nets as wires from the pin that
// drives them to each pin they drive, a part of a bus labelled with its
// bits ([7:4]). Clocks, resets and nets that drive many pins (more than
// stub_fanout) are not wired: a stub with the net's name at each pin.
// Laid out left to right in layers by blit's layered engine
// (diagram_layered); each wire runs across and down from its pin to the
// next, a wire back to the left round under what is between. Drawn as a
// Drawing (diagram.hpp), so it is painted as the Markdown preview's
// pictures are. (Stage 2: channels that keep wires apart, fan-out trunks,
// bus rippers.)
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
};

struct SchWire {
    int from = 0, from_pin = 0, to = 0, to_pin = 0;
    std::string net;    // the net's name, where it has one
    u32 width = 1;
    std::string slice;  // the bits of the driver's pin it takes, where not all of them ("[7:4]")
    std::vector<DiagramVec> pts;  // laid out
};

struct SchStub {
    int node = 0, pin = 0;
    bool out = false;
    std::string net;       // the net's name, or a constant's value (8'h55)
    bool value = false;    // a constant driven into the pin
};

struct SchOptions {
    u32 stub_fanout = 16;  // a net that drives more pins than this is drawn as stubs
};

struct Schematic {
    std::string module, shown;
    std::vector<SchNode> nodes;
    std::vector<SchWire> wires;
    std::vector<SchStub> stubs;
    std::vector<DiagramVec> dots;  // where a wire branches off a trunk
    float w = 0, h = 0;
    std::string note;  // (what could not be shown as it is, said beside it)
};

// The module as nodes and wires, laid out for a style (its font and size).
// False with *why when it is too large to lay out, or asked to stop.
bool schematic_build(const Netlist& nl, const NlModule& m, const SchOptions& opt, const DiagramStyle& style, Schematic* out, std::string* why);
// Drawn, a node lit (-1: none).
void schematic_draw(const Schematic& s, const DiagramStyle& style, int lit, Drawing* out);
// The node at a point (points), or -1.
int schematic_hit(const Schematic& s, float x, float y);
// The node nearest to `from` the way (dx, dy) points (h j k l), or -1.
int schematic_step(const Schematic& s, int from, int dx, int dy);
// (Tests.) Each node with its pins, each wire, each stub, a line each.
std::string schematic_dump(const Schematic& s);

}  // namespace blit

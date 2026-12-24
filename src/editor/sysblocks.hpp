#pragma once
// A system of blocks: blocks with typed ports, wired to each other, drawn
// on a canvas and kept as text in the repository (a .blocks file, or a
// ```blocks fence in Markdown). A statement a line:
//
//   system "Camera"                       # its title
//   type pixels = axis[24]                # a name for a type
//   block cam "Image sensor" at 0 0       # a name, a label, its place
//     in  clk    clock                    # its ports: in, out or io,
//     out video  pixels                   # a name and a type[width]
//   block isp at 30 0
//     in  raw    axis[32]
//   wire cam.video -> isp.raw "frames"    # 24 bits to 32: marked
//
// An input may have an address and a size, and is then a slave that several
// masters may be wired to; and a block may say what it is made of:
//
//   block timer
//     module timer_axil                   # its HDL module (none said: its name)
//     param  WIDTH 16                     # a parameter of it
//     regs   "timer.rdl"                  # its register map
//     in  s_axi  axil[32] at 0x4000_0000 4K
//   block cpu
//     external                            # outside the system: no module of it
//
// A type is any word, its width in bits any number: nothing here knows a
// bus, a language or a vendor. Two ends match where their types are the same
// once names are followed, and their widths, where both say one.
//
// This is the text read (each statement with its line; one that does not
// read is said and left as it is), its connections checked, and the canvas's
// edits as changes to the text: only the statements an edit is of are
// touched, so comments, order and spacing stay. Where the blocks and wires
// are is the text's too, in whole cells of a grid (sysblocksdraw.cpp), so
// that the same text is the same picture everywhere.
// Pure: text in, data out. appsyscanvas.cpp has the keys and the mouse.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "diagramlang.hpp"
#include "diagrampage.hpp"
#include "textchange.hpp"

namespace blit {

enum class SysDir : u8 { kIn, kOut, kIo };

struct SysType {
    std::string name;  // ("": not said, and not checked)
    u32 width = 0;     // bits; 0: not said, and not checked
};

struct SysPort {
    std::string name;
    std::string type;  // as written ("pixels"),
    SysType is;        // and what that is ("axis", 24)
    SysDir dir = SysDir::kIn;
    u32 line = 0;      // (from 1)
    std::string at;    // an address and a size as written ("0x4000_0000 4K"; "": none),
    u64 base = 0, size = 0;  // and what they are (size 0: they do not read)
    bool clash = false;      // another that a same master reaches has some of these addresses
    u64 last() const { return base + (size - 1); }
};

// What a block says of itself: "module", "param", "regs" (a file) or "external".
struct SysFact {
    std::string what, name, value;  // (name: a param's)
    u32 line = 0;
};

struct SysBlock {
    std::string name, label;
    bool placed = false;  // (its text says where it is)
    int x = 0, y = 0;     // its top left, in cells
    u32 line = 0;
    std::vector<SysPort> ports;
    std::vector<SysFact> facts;
    const SysFact* fact(std::string_view what) const;  // (null: not said)
    u32 last_line() const;                             // the last its statements are on
};

struct SysEnd {
    int block = -1, port = -1;
    bool operator==(const SysEnd&) const = default;
};

struct SysWire {
    SysEnd from, to;
    std::string label;
    std::string wrong;  // why its ends do not go together ("": they do),
    std::string mark;   // in short, for the drawing ("24 ≠ 32 bits")
    u32 line = 0;
};

struct SysMistake {
    u32 line = 0;
    std::string text;
};

struct SysDesign {
    std::string title;
    u32 title_line = 0;
    std::vector<SysBlock> blocks;
    std::vector<SysWire> wires;
    std::vector<SysMistake> mistakes;  // statements that do not read (left out of the rest), and addresses two have
    std::vector<std::pair<std::string, SysType>> types;
    int find(std::string_view block) const;            // -1: none
    SysEnd end(std::string_view dotted) const;         // "cam.video"
    std::string name(SysEnd e) const;                  // (the other way)
    const SysPort& port(SysEnd e) const { return blocks[static_cast<size_t>(e.block)].ports[static_cast<size_t>(e.port)]; }
};

// Every block has a place: those the text gives none are laid out in layers
// along their wires, below those it does.
SysDesign sys_read(std::string_view text);
bool sys_file(std::string_view path);  // a .blocks file

// Two types an interconnect goes between, so that a wire may join them where
// its input has an address: AXI4 with its bursts, and without (AXI4-Lite).
bool sys_bridged(std::string_view a, std::string_view b);
std::string sys_address(u64 a);  // "0x4000_0000"

// Why a wire from one port to another does not go together ("": it does),
// and in short; `design` is asked what else drives the port it goes to
// (`but`: the wire that is this one, or -1).
std::string sys_wrong(const SysDesign& d, SysEnd from, SysEnd to, int but, std::string* mark = nullptr);

// ---------------------------------------------------------------- what is chosen

// A block, a port or a wire, by the id its node has in the drawing: "cam",
// "cam.video", "~3" (the fourth wire).
struct SysPick {
    enum Kind : u8 { kNone, kBlock, kPort, kWire } kind = kNone;
    SysEnd at;      // a block's (port -1) or a port's
    int wire = -1;
};
SysPick sys_pick(const SysDesign& d, std::string_view id);
std::string sys_wire_id(size_t wire);

// ---------------------------------------------------------------- edits

// An edit of the text: its changes (none, and why not), and what is chosen
// once it is made.
struct SysEdit {
    std::vector<TextChange> changes;
    std::string why;
    std::string chosen;
};

// A block added at a place (nearby, where that is taken) from what was typed
// (cam "Image sensor"); a port added to a block (out video axis[24]; no
// direction: in; a slave's address and size after its type); a wire between two ports (made to run from the one that
// drives), or its why where it cannot be.
SysEdit sys_add_block(std::string_view text, std::string_view typed, int x, int y);
SysEdit sys_add_port(std::string_view text, std::string_view block, std::string_view typed);
SysEdit sys_add_wire(std::string_view text, SysEnd a, SysEnd b);
// What is chosen as one types it, and that typed anew: renamed (its wires
// follow), its label or type changed. Nothing chosen: the system's title.
std::string sys_typed(const SysDesign& d, const SysPick& p);
SysEdit sys_retype(std::string_view text, const SysPick& p, std::string_view typed);
// It taken out, a block and a port with their wires.
SysEdit sys_remove(std::string_view text, const SysPick& p);
// A block moved by so many cells; every block's place chosen anew. The
// blocks the text gave no place are given the one they were drawn at.
SysEdit sys_move(std::string_view text, int block, int dx, int dy);
SysEdit sys_arrange(std::string_view text);

// The wires that could be made from a port (or from any port of a block:
// port -1), those that go together first.
struct SysChoice {
    SysEnd from, to;
    std::string wrong;
};
std::vector<SysChoice> sys_choices(const SysDesign& d, SysEnd from);

// ---------------------------------------------------------------- the drawing (sysblocksdraw.cpp)

// Where everything is, in cells. A block's ports: in on its left, out on its
// right, io on the right unless a wire comes to it.
struct SysBox {
    int x = 0, y = 0, w = 0, h = 0;
};
struct SysPin {
    int x = 0, y = 0;
    bool right = false;
};
struct SysPlan {
    std::vector<SysBox> boxes;
    std::vector<std::vector<SysPin>> pins;                 // each block's ports'
    std::vector<std::vector<std::pair<int, int>>> routes;  // each wire's corners, from its first end to its last
    std::vector<std::pair<int, int>> joins;                // where a wire leaves another of the same net
};
SysPlan sys_plan(const SysDesign& d, bool routed);
SysBox sys_box_size(const SysBlock& b, const SysDesign& d);  // (w and h)
// Blocks the text gives no place given one (`all`: every block).
void sys_place(SysDesign* d, bool all);
// A place for a w by h box at or below (x, y), clear of the others.
std::pair<int, int> sys_free(const SysPlan& p, int x, int y, int w, int h);
// The block or the port at a point (in cells); the nearest block to one, to
// its left (-1, 0), right, above or below: -1, none.
SysEnd sys_at(const SysPlan& p, float x, float y);
int sys_toward(const SysPlan& p, int from, int dx, int dy);

// A source as the drawing takes it (diagram_make): the text with a first
// line that says it is one of these. What a drag under way adds to it: the
// cells shown (held while the mouse is down, so that nothing moves under
// it), and a wire being pulled from a port to a point.
struct SysHeld {
    bool on = false;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::string pull;  // the port
    float px = 0, py = 0;
};
std::string sys_source(std::string_view text, const SysHeld& held = {});
bool sys_is_source(std::string_view source);

// The languages' table's reader (diagramlang.hpp), and a file's page in a
// diagram tab: its blocks, ports and wires as its nodes, with their keys.
std::vector<DiagramSaid> sys_said(std::string_view source);
DiagramPage sys_page(const std::string& name, std::string_view text, const std::string& path, const SysHeld& held = {});

}  // namespace blit

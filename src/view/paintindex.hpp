#pragma once
// What a frame drew and where a click in it goes, kept for the inspector of
// blit's own interface (appuiinspect.cpp, Debug builds): each thing painted
// (a split's text, a box of cells, its words, a label, an icon, a fill, a
// picture) with the source line that asked for it, all of it and what of it
// shows, its font, its colour, the GPU draws it became; and each region a
// click does something in, with the line that says so. Plain data and its
// questions, no window and no GPU: the renderer fills one while it makes a
// frame (render.cpp), and nothing else makes one, so a Release build has none.
//
// Later users of it (a drive test, a comparison of two frames) take a
// PaintLog, give it to Renderer::keep_paint(), and ask last().
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

// A rectangle in the window's pixels: [x0, x1) by [y0, y1).
struct PaintRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    bool has(int x, int y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
    bool holds(const PaintRect& r) const { return r.x0 >= x0 && r.y0 >= y0 && r.x1 <= x1 && r.y1 <= y1; }
    PaintRect cut(const PaintRect& r) const;  // what the two share (empty: all 0)
    PaintRect grown(int by) const { return {x0 - by, y0 - by, x1 + by, y1 + by}; }
    bool operator==(const PaintRect&) const = default;
};

enum class PaintKind : u8 {
    kView,     // a split's text, a grid of cells
    kBox,      // a box drawn over the text: a grid of cells with a margin (frame.hpp's Popup)
    kWords,    // a run of a box's cells: one ink, one line of the source
    kLabel,    // words in the UI face
    kIcon,
    kFill,     // a filled box
    kPicture,  // any other picture
};
const char* paint_kind_name(PaintKind k);

// The parts of the window in the order a click is offered to them
// (App::handle_event's case for a button going down: keep the two alike).
// kRightFirst: what the right strip looks for before its rows.
enum class PaintPart : u8 {
    kMenu, kPicker, kLeader, kFinder, kToasts, kStatus, kChooser, kInspector, kRightFirst, kRight, kSerialDock, kFrame,
    kPanelCards, kPanel, kDrawer, kStart, kRunButton, kContent, kDivider, kTabBar, kCrumbs, kSticky, kMinimap, kScrollBar, kText,
};
const char* paint_part_name(PaintPart p);

// A cell of a view or a box: its slot and bits, and the character it shows
// (Font::slot_char; 0: not one character, a ligature's slice or an icon).
struct PaintCell {
    u32 cell = 0, shows = 0;
};

struct PaintOp {
    PaintKind kind = PaintKind::kPicture;
    std::source_location at;    // who asked for it (line 0: not known)
    PaintRect bounds;           // all of it
    PaintRect clip;             // what it may draw in
    PaintRect shown;            // what of it is drawn: the two and the window
    int parent = -1;            // kWords: the box its cells are in
    u32 layer = 0;              // how many of the frame's boxes are under it
    int pad_x = 0, pad_y = 0;   // kBox: from its edge to its first cell
    // kView, kBox: its cells (PaintIndex::cell_at), their size, and the pixel the first is at.
    u32 cols = 0, rows = 0, first_cell = 0;
    int cell_w = 0, cell_h = 0, grid_x = 0, grid_y = 0;
    std::string text;           // kWords, kLabel: what it says
    std::string font;           // the face's file
    float font_px = 0;
    bool bold = false;
    bool code = false;          // kLabel: in the code font
    float ink[4] = {0, 0, 0, 0};  // (kFill, kIcon: its colour; kBox, kView: its background)
    int ink_slot = -1;          // kWords: which of the theme's inks
    float opacity = 1, radius = 0;
    bool solid = false;         // nothing under it shows through
    u32 picture = 0;            // the picture's id
    u64 content = 0;            // changes with what it shows
    // What it became: its draws among the frame's (none: nothing of it shows).
    u32 first_draw = 0, draws = 0;
    const char* pipe = "";      // the first's pipeline
    bool changed = false;       // not as it was in the frame before
};

// One GPU draw: its pipeline's name, the rectangle it was cut to, and what
// it draws.
struct PaintDraw {
    const char* pipe = "";
    PaintRect cut;
    int op = -1;
};

// A region a click does something in.
struct PaintHit {
    PaintRect bounds, shown;
    PaintPart part = PaintPart::kText;
    std::string name;       // what it is ("toolbar button")
    std::string detail;     // which ("Build")
    std::source_location at;
    u32 layer = ~0u;        // how many of the frame's boxes there were when it was told of: a later one over it is not its own (~0: not known)
    bool area = false;      // a whole part's ground, under its controls: not a control itself
};

// What is known of a label, an icon or a fill beyond its picture: told by
// the painter (uipaint.cpp) for the frame's picture of that number.
struct PaintLabel {
    PaintKind kind = PaintKind::kPicture;
    std::string text, font;
    float font_px = 0;
    bool bold = false, code = false;
    float ink[4] = {0, 0, 0, 0};
};

// A colour of the theme by its name.
struct PaintRole {
    std::string name;
    float rgba[4] = {0, 0, 0, 0};
};

enum class HitState : u8 {
    kSeen,     // something is drawn there to click on
    kUndrawn,  // nothing is
    kCovered,  // something is, all of it under something else
    kCutOff,   // no pixel of it is in the window
    kArea,     // (a part's ground: not judged)
};
const char* hit_state_name(HitState s);

// A line an edge lies on, with what else has an edge there (off 0) or misses
// it by a few pixels.
struct PaintGuide {
    bool down = false;   // a vertical line (an x); else across (a y)
    int at = 0, off = 0;
    int from = 0, to = 0;  // how far it runs, over all that is on it
    u32 count = 0;       // of others
};

struct PaintTile {
    PaintRect at;
    u32 count = 0;  // draws over it
};

class PaintIndex {
public:
    // ---- filled while a frame is made
    void begin(int w, int h);
    // While it is laid out.
    void label(u32 picture, PaintLabel l);
    void hit(PaintHit h);
    void own_from(u32 popups, u32 pictures) { own_popups_ = popups, own_pictures_ = pictures; }  // (from these on, the inspector's own: left out)
    bool own_popup(u32 i) const { return i >= own_popups_; }
    bool own_picture(u32 i) const { return i >= own_pictures_; }
    const PaintLabel* label_of(u32 picture) const;
    // By the renderer, once it is laid out: the op's number.
    int add(PaintOp op);
    // A grid's cells kept (`shows` says what a slot shows), for the op just
    // added, and, for a box, each run of them in one ink from one source line
    // an op of its own (`sites`: a place a cell, or null).
    template <class Shows>
    void cells(int op, const u32* cells, const std::source_location* sites, const float* inks, Shows&& shows) {
        PaintOp& o = ops_[static_cast<size_t>(op)];
        o.first_cell = static_cast<u32>(cells_.size());
        const size_t n = static_cast<size_t>(o.cols) * o.rows;
        cells_.reserve(cells_.size() + n);
        for (size_t i = 0; i < n; ++i) cells_.push_back({cells[i], shows(cells[i])});
        kept_cells(op, sites, inks);
    }
    void drawn(int op, const char* pipe, const PaintRect& cut);
    void end(const PaintIndex* before);  // what changed since `before`, and its signature

    // ---- asked
    int width() const { return w_; }
    int height() const { return h_; }
    std::span<const PaintOp> ops() const { return ops_; }
    std::span<const PaintDraw> draws() const { return draws_; }
    std::span<const PaintHit> hits() const { return hits_; }
    // What is drawn at a pixel, the topmost first.
    std::vector<int> stack(int x, int y) const;
    // The topmost (-1: nothing); the region a click there is for (-1: none).
    int visible(int x, int y) const;
    int click(int x, int y) const;
    // The smallest thing under `op` that it lies within (-1: the window).
    int container(int op) const;
    // The cell of a view or a box at a pixel (null: its margin).
    const PaintCell* cell_at(const PaintOp& op, int x, int y, u32* col = nullptr, u32* row = nullptr) const;
    HitState state(const PaintHit& h) const;
    // The edges of `op` and what else beside it in its container has one
    // there, or within `near` pixels.
    std::vector<PaintGuide> guides(int op, int near) const;
    // How many draws cover a pixel; the window as tiles of `tile` pixels,
    // those with two draws or more, alike ones side by side as one.
    u32 overdraw(int x, int y) const;
    std::vector<PaintTile> overdraw_tiles(int tile) const;
    // A number that is the same while the frame shows the same.
    u64 signature() const { return signature_; }
    // Times what is at this place from this line has changed since the first frame.
    u32 changes(const PaintOp& op) const;
    bool any_changed() const { return any_changed_; }
    // The bytes it holds.
    size_t bytes() const;

    // The whole answer for a pixel, in lines: what is drawn there and what a
    // click is for, each with its source line and its bounds, and what else
    // is drawn there. `depth`: of the things there, the one told of in full
    // (0 the topmost, which is the one seen).
    std::string say(int x, int y, std::span<const PaintRole> roles, size_t depth = 0) const;
    std::string say_op(int op, int x, int y, std::span<const PaintRole> roles) const;
    std::string say_hit(int hit) const;

private:
    void kept_cells(int op, const std::source_location* sites, const float* inks);
    bool above(int a, int b) const;  // a is drawn over b
    u64 key(const PaintOp& op) const;

    int w_ = 0, h_ = 0;
    u32 own_popups_ = ~0u, own_pictures_ = ~0u;
    std::vector<PaintOp> ops_;
    std::vector<PaintDraw> draws_;
    std::vector<PaintHit> hits_;
    std::vector<PaintCell> cells_;
    std::unordered_map<u32, PaintLabel> labels_;
    struct Was {
        u64 content = 0;
        u32 changes = 0;
    };
    std::unordered_map<u64, Was> was_;  // (by place and line)
    std::vector<u64> keys_;             // (each op's)
    u64 signature_ = 0;
    bool any_changed_ = false;
};

// The last frame's index and the one being made: what the renderer is given.
class PaintLog {
public:
    PaintIndex& building() { return now_; }
    const PaintIndex& last() const { return last_; }
    u64 frames() const { return frames_; }
    void finish();  // the frame is drawn: it is the last one now
    // What the last frame in which anything changed had changed: where, how
    // often so far, and the line that draws it.
    struct Change {
        PaintRect at;
        u32 times = 0;
        std::source_location from;
    };
    const std::vector<Change>& changed() const { return changed_; }

private:
    PaintIndex now_, last_;
    std::vector<Change> changed_;
    u64 frames_ = 0;
};

// A source file's path from the repository's root ("src/app/appstudio.cpp"),
// and a function's name alone ("StudioFeature::studio_layout").
std::string_view paint_file(std::string_view path);
std::string paint_function(std::string_view signature);
// "src/app/appstudio.cpp:402 StudioFeature::studio_layout" ("?": not known)
std::string paint_from(const std::source_location& at);
// What an ink of the theme is for ("muted").
std::string paint_ink_name(u32 ink);
// The name of a colour among a theme's ("" none).
std::string_view paint_role(std::span<const PaintRole> roles, const float rgba[4]);

}  // namespace blit

#pragma once
// What a frame shows, as the painters fill it in: the views of text, the
// popups (each a grid of cells), the pictures, the theme, and how drawing
// one went. Plain data: the GPU that draws it is the Renderer's
// (render.hpp), which few files need.
#include <functional>
#include <string>
#include <vector>

#include "compat.hpp"
#include "grid.hpp"
#include "paintsite.hpp"

namespace blit {

class PaintIndex;

struct Theme {
    float bg[4], fg[4], sel[4], cursor[4];
    float thumb[4];  // scroll thumb colour; the fourth value is its opacity
    float popup_bg[4], popup_border[4];
    float tint[4];  // washed over where something being dragged would land: rgb, and how strongly in a
    float hover[4];   // the background of a popup's cells under the mouse
    float shadow = 0.4f;  // how dark a popup's shadow is at its darkest (0..1)
    // Ink colours a cell can pick; [0] is plain text, the last eight have
    // fixed meanings (see grid.hpp).
    float palette[32][4];
};

// A box drawn over the text: a grid of cells of its own, with a margin and
// an outline. Completion lists and hover text are these, and so are the
// tab bars, the line numbers and the side panel. Lengths are in pixels.
struct Popup {
    int x = 0, y = 0, w = 0, h = 0;  // the box, in pixels
    int pad_x = 0, pad_y = 0;        // from the box's edge to its first cell
    u32 cols = 0, rows = 0;
    const u32* cells = nullptr;      // cols * rows of them
    float border_px = 1;             // width of the outline
    // Its background and the background of its "selected" cells, when they
    // are not the theme's for popups (rgba; null = the theme's).
    const float* bg = nullptr;
    const float* sel = nullptr;
    // Other backgrounds for selected cells: a selected cell whose bits 21-23
    // (kCellDecoShift) hold 1 to 7 is that colour of these eight (rgba each;
    // the first is not used). A profile's flame graph is drawn this way.
    const float* tones = nullptr;
    // Its own ink colours, in place of the theme's (32, rgba): a terminal's.
    const float* palette = nullptr;
    // Its looks. A box with none of these is drawn as it always was.
    float radius = 0;                     // of its corners
    float shadow = 0;                     // how far its shadow reaches; 0: it casts none
    float shadow_dx = 0, shadow_dy = 0;   // which way the shadow falls
    float shadow_alpha = 1;               // of the theme's darkness for shadows
    float opacity = 1;                    // of all of it: below 1 while it fades in
    // Runs of selected cells (and of cells under the mouse) as rounded
    // boxes: the radius (0: the cells themselves, square), and how far
    // inside the cells' own edges the box is (negative: it reaches out into
    // the margin).
    // A run that reaches the grid's first or last column goes on
    // into the margin by pill_out.
    float pill = 0, pill_dx = 0, pill_dy = 0, pill_out = 0;
    // What it draws outside its box (its shadow) stays inside this
    // rectangle, x0 y0 x1 y1, if it has any area.
    int clip[4] = {0, 0, 0, 0};
    // Chrome (the finder, the panels, menus): its words drawn in the UI
    // face over its cells, at their columns (App::ui_cells), but for each
    // row's cells from code_from[row] on (0: the whole row; null: none) and
    // the inks in code_inks (a bit an ink): code, paths and what is typed,
    // in the code font. The renderer does not look at these.
    bool ui = false;
    const u16* code_from = nullptr;
    // What starts at right_from[row] ends its list: in the UI face, set flush
    // right at its last cell (0xFFFF: nothing; null: no row's).
    const u16* right_from = nullptr;
    u32 code_inks = 0x3FFFEu;  // (the syntax colours, 1 to 17)
    // Drawn in another font than the frame's, at its cell size: one with a
    // page of the atlas (Renderer::set_pages), a split zoomed to another
    // size (its line numbers). Its cells are made in the frame's font all
    // the same, and are put in this one's (Font::translate), unless
    // own_cells says they were made in it (a zoomed split's sticky lines,
    // filled as its text is). Null: the frame's.
    Font* font = nullptr;
    bool own_cells = false;
#if BLIT_DEV
    const PaintSite* sites = nullptr;  // the line that wrote each of its cells (paintsite.hpp; null: not known)
#endif
};

// One text view: the visible part of a document, in a rectangle of the
// window that is its alone. A window split in three has three.
struct TextView {
    const Buffer* buf = nullptr;
    GridSpec grid;
    float origin[2] = {0, 0};            // grid-space position of the rectangle's top-left pixel
    int x = 0, y = 0, w = 0, h = 0;      // the rectangle, in pixels
    u32 blank_rows = 0;                  // grid rows left empty above the text: the view is pulled down past its top
    float cursor[4] = {-1, -1, -1, -1};  // x0 y0 x1 y1 in window pixels
    float thumb[4] = {-1, -1, -1, -1};
    float tint[4] = {-1, -1, -1, -1};    // a rectangle washed with the theme's tint
    bool cursor_block = false;           // the cursor is a block over a character, which shows through it
    float thumb_alpha = 1;               // of the theme's opacity for the scroll thumb: it fades away when left alone
    // Corner radii, in pixels: of what is selected (0 while nothing is, so
    // that no pixel looks for corners), of the cursor, of a search match, of
    // the tinted rectangle.
    float sel_radius = 0, cursor_radius = 0, match_radius = 0, tint_radius = 0;
    float dim = 0;                       // how far the view is dimmed toward the background (0..1)
    u32 after = 0;                       // drawn after this many of the frame's popups (0: under them all): the drawer's
    // Kept by the view's owner from frame to frame; null: the renderer's own.
    AnchorCache* anchors = nullptr;
    GuideCache* guides = nullptr;
    // The font its text is drawn in, when it is not the frame's: one with a
    // page of the atlas (Renderer::set_pages), for a split zoomed to another
    // size. The grid, the origin and the rectangles above are in its cells.
    // Its notes and inserts are cells of the frame's font, put in this
    // one's as they are laid in.
    Font* font = nullptr;
};

// (Sixteen splits: each has a tab bar and line numbers among the popups,
// and there is a line between each two of them, so the popups grow with it.)
inline constexpr u32 kMaxViews = 16;
inline constexpr u32 kMaxPopups = 96;
inline constexpr u32 kMaxPictures = 4096;  // (the chrome's labels and icons, a PDF's pages, and a box over each line of what is chosen or found on them)

// A picture drawn in a frame (one Renderer::image_add() was given).
struct PictureDraw {
    u32 image = 0;
    float rect[4] = {};  // where all of it is: x0 y0 x1 y1, px (it may go past the clip)
    int clip[4] = {};    // what of the window it may draw in: x0 y0 x1 y1, px
    u32 after = 0;       // drawn after this many of the frame's popups (0: over the text, under every popup)
    float radius = 0;    // its corners, px
    float opacity = 1;
    bool sharp = false;  // each of its pixels a square (drawn much larger than it is), not smoothed
    bool clear = false;  // some of its pixels are see-through
    float checker = 0;   // squares of this size (px) behind its clear pixels; 0: none
    float check_a[4] = {}, check_b[4] = {};
};

// Everything the renderer needs for one frame besides the text itself.
struct FrameDesc {
    PaintSlots<TextView, kMaxViews> views;  // (arrays: see paintsite.hpp)
    u32 view_count = 0;
    float guide_px = 1;                // width of an indent line
    float scale = 1;                   // pixels to a point (2 on a display of double density)
    // The wavy underline: period, amplitude, thickness, and how far its
    // middle sits above the bottom of the cell, all in pixels.
    float squiggle[4] = {8, 2, 1.5f, 3.5f};
    PaintSlots<Popup, kMaxPopups> popups;
    u32 popup_count = 0;
    PaintSlots<PictureDraw, kMaxPictures> pictures;
    u32 picture_count = 0;
    Theme theme{};
#if BLIT_DEV
    PaintIndex* noting = nullptr;  // where what is clicked is told of (paintnote.hpp); null: nobody asks
#endif
};

// Called once the target size is known; fills in the frame description.
using LayoutFn = function_ref<void(int w, int h, FrameDesc& fd)>;

struct FrameStats {
    u64 fill_ns = 0;   // text -> cells
    u64 layout_ns = 0; // deciding what goes where, popups included
    u64 cpu_ns = 0;    // whole draw() call minus the wait for a swapchain image
    u64 wait_ns = 0;   // blocked waiting for a swapchain image
    // Where cpu_ns went, besides fill_ns:
    u64 begin_ns = 0;   // waiting for a frame's memory to be free (the GPU is behind)
    u64 upload_ns = 0;  // new glyphs in the atlas, staged (the cells need no copying)
    u64 pass_ns = 0;    // uniforms and draws, made into commands
    u64 submit_ns = 0;  // handing the frame to the GPU
    bool uploaded = false;
};
// What drawing a frame came to (Renderer::draw, App::frame). kLost: the GPU
// device (or the window's surface) is gone; Renderer::recover() makes it
// again.
enum class FrameResult { kDrawn, kSkipped, kFailed, kLost };

}  // namespace blit

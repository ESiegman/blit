#pragma once
// The renderer: what a frame shows, as cells and a few draws. Each draw is
// a triangle that covers the window, cut to a rectangle, whose fragment
// shader reads the cells and the glyph atlas. The GPU behind it is Metal on
// Apple's systems and Vulkan elsewhere (gpu.h); SDL has the window.
// (SDL_Window: SDL_video.h, small, rather than all of SDL.)
#include <SDL3/SDL_video.h>

#include <functional>
#include <memory>
#include <unordered_map>
#include <string>
#include <vector>

#include "buffer.hpp"
#include "font.hpp"
#include "gpu.h"
#include "grid.hpp"

namespace blit {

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
    u32 code_inks = 0x3FFFEu;  // (the syntax colours, 1 to 17)
    // Drawn in another font than the frame's, at its cell size: one with a
    // page of the atlas (Renderer::set_pages), a split zoomed to another
    // size (its line numbers). Its cells are made in the frame's font all
    // the same, and are put in this one's (Font::translate), unless
    // own_cells says they were made in it (a zoomed split's sticky lines,
    // filled as its text is). Null: the frame's.
    Font* font = nullptr;
    bool own_cells = false;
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
    TextView views[kMaxViews];
    u32 view_count = 0;
    float guide_px = 1;                // width of an indent line
    float scale = 1;                   // pixels to a point (2 on a display of double density)
    // The wavy underline: period, amplitude, thickness, and how far its
    // middle sits above the bottom of the cell, all in pixels.
    float squiggle[4] = {8, 2, 1.5f, 3.5f};
    Popup popups[kMaxPopups];
    u32 popup_count = 0;
    PictureDraw pictures[kMaxPictures];
    u32 picture_count = 0;
    Theme theme{};
};

// Called once the target size is known; fills in the frame description.
using LayoutFn = std::function_ref<void(int w, int h, FrameDesc& fd)>;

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

class Renderer {
public:
    // kLost: the GPU device (or the window's surface) is gone; recover()
    // makes it again.
    enum Result { kDrawn, kSkipped, kFailed, kLost };
    enum PresentMode { kVsync, kImmediate, kMailbox };

    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    ~Renderer();

    // win may be null for offscreen-only use (benchmarks, screenshots).
    // frames_in_flight: how many frames may be under way at once (0: 2).
    bool init(SDL_Window* win, int frames_in_flight, bool debug, std::string* err);
    // After kLost: the device destroyed and made again (with the CPU's
    // driver, lavapipe, where the GPU's will not start again), for every
    // window, with the atlas, its pages and its glyphs sent again. Pictures
    // are not: those made before are gone (drawn as nothing; dropping or
    // updating one does nothing), and their owners make them again, as
    // device_generation() going up tells them. False if no device can be
    // made (then try again later: the window can still be drawn into once
    // one can).
    bool recover(std::string* err);
    // How many times the device has been made again (0 at first).
    u32 device_generation() const { return device_gen_; }
    // For the tests: the device taken as lost (the next frame is kLost).
    void test_lose();
    // The frame's font: the atlas is its alone (any pages go: set them
    // again).
    bool set_font(Font& font, std::string* err);
    // Fonts beside the frame's that views and boxes may be drawn in (the
    // sizes zoomed splits have: TextView::font): each a page of the atlas,
    // below the frame font's glyphs, in the one texture, its slots moved
    // past the rows above it (the shader takes a view's cell size and
    // slots per row from its uniforms, so it needs nothing else). None: the
    // atlas is the frame font's as it always was, and a frame does no more
    // than it did. False if they do not fit (the texture's height, a cell's
    // 16 bits of slot): nothing changes then.
    bool set_pages(std::span<Font* const> fonts, std::string* err);
    bool has_page(const Font* f) const;
    bool set_present_mode(int mode);   // false if the GPU has no such mode
    // How many images of the window may be under way (2 or 3; see gpu.h).
    void set_images(int n);
    bool set_offscreen(int w, int h);  // 0,0 switches back to the window
    // More windows than init()'s, drawn with the same atlas and pictures:
    // the id draw() and acquire() are pointed at with use_window() (0:
    // init()'s), or 0 if it cannot be made. A frame acquired in one is given
    // up when another is chosen.
    int add_window(SDL_Window* win, std::string* err);
    void drop_window(int id);
    bool use_window(int id);
    int window_in_use() const { return using_; }

    Result draw(Font& font, LayoutFn layout, FrameStats* stats = nullptr);
    // What a frame waits for (its memory, an image of the window to draw
    // into) waited for ahead of draw(), so that input that comes in during
    // the wait can still be taken in and be in that frame. draw() then uses
    // it. kDrawn: there is a frame to draw into.
    Result acquire();
    bool acquired() const { return acquired_; }
    void release();  // a frame acquired and not to be drawn after all

    // A picture (RGBA, colours multiplied by alpha) for PictureDraw: its id,
    // or 0 if it could not be made. Ids are never given twice, across a
    // device made again too. Dropped when it is not wanted any more.
    // mips false: no smaller copies of it, for one changed often and drawn
    // no smaller than it is (the inspector's tiles).
    u32 image_add(const u8* rgba, int w, int h, bool mips = true);
    // A rectangle of one made again (w * h pixels, rows packed, at x, y),
    // from the next frame on: false where it could not be.
    bool image_update(u32 id, int x, int y, int w, int h, const u8* rgba);
    void image_drop(u32 id);

    // Blocks until the GPU has finished everything submitted so far.
    void wait_idle();
    // Reads back the offscreen target as RGBA bytes.
    bool read_pixels(std::vector<u8>& rgba, int* w, int* h);

    // The colour emoji the last frame drew (see Font::Colour), for the tests.
    const std::vector<PictureDraw>& emoji_drawn() const { return emoji_; }
    // For the tests: the cells of one text view (by its index; -1: none) as
    // the frames from now on draw them, and how many columns a row has.
    void keep_view(int view) { keep_view_ = view; }
    const std::vector<u32>& kept_cells(u32* cols) const {
        *cols = kept_cols_;
        return kept_;
    }

    const char* driver() const;
    // How it draws (the window's format, how many images are under way):
    // a line for --doctor.
    const char* draw_info() const;
    // Drawing with the CPU (Vulkan's lavapipe): asked for (--software,
    // BLIT_SOFTWARE=1), or as the GPU could not be used (then why not).
    bool software() const { return software_; }
    const std::string& gpu_failed() const { return gpu_failed_; }
    // What making the GPU device took: compiling or loading the shaders,
    // making the pipelines, and whether those came from the cache.
    void setup_times(u64* library_ns, u64* pipelines_ns, bool* cached) const;

private:
    // Colour emoji (see Font::Colour): each glyph's picture on the GPU by
    // its first slot, for the atlas generation it was made in; the text
    // views' rows a pictograph is in; this frame's pictures of them, drawn
    // with the frame's own pictures.
    std::vector<u8> pict_rows_;
    std::vector<PictureDraw> emoji_;
    bool view_colour_[kMaxViews] = {};  // (each view: colour glyphs on show, so the shader that draws them)
    void find_emoji(Font& font, const FrameDesc& fd, const u32* cells, const u32* view_base, const u32* row_base);
    std::vector<u32> insert_starts_;  // (a view scrolled sideways past inlay hints: where each row starts, see render.cpp)
    // The atlas's pages (set_pages): each font's first row in the texture
    // and what is added to its slots; and, while there are any, the whole
    // texture's pixels, the frame font's and each page's rows copied in.
    struct Page {
        Font* font = nullptr;
        int y0 = 0;
        u32 add = 0;
    };
    Font* base_ = nullptr;
    std::vector<Page> pages_;
    std::vector<u8> atlas_;
    int atlas_w_ = 0, atlas_h_ = 0;
    bool drawing_ = false;  // (in draw(): the pages stay as they are until it is done)
    const Page* page_of(const Font* f) const;
    void upload_pages(bool all, bool* changed);
    std::vector<GridNote> notes_tr_, inserts_tr_;  // (a zoomed view's notes, put in its font)
    std::vector<u32> note_cells_tr_;
    void translate_notes(const Font& from, Font& to, GridSpec& g);
    int keep_view_ = -1;
    std::vector<u32> kept_;
    u32 kept_cols_ = 0;
    SDL_Window* win_ = nullptr;  // the window drawn into now
#if defined(__APPLE__)
    void* view_ = nullptr;  // the window's Metal view, made by SDL (Vulkan has none)
#endif
    SDL_Window* first_ = nullptr;  // init()'s
    struct Extra {
        int id = 0;        // the id add_window() gave
        int gpu = 0;       // the device's for it (made again with the device)
        SDL_Window* win = nullptr;
        void* view = nullptr;
        void* surface = nullptr;  // (what the device was given for it)
    };
    int next_extra_ = 0;
    std::vector<Extra> extra_;
    int using_ = 0;
    BlitGpu* gpu_ = nullptr;
    // What recover() needs to make the device again as it was: how it was
    // made, and what has been set on it since.
    void* surface_ = nullptr;  // (init()'s view: the window, or its Metal layer)
    int frames_in_flight_ = 0;
    bool debug_ = false;
    int present_ = -1;  // (the last mode set: BLIT_PRESENT_*)
    u32 device_gen_ = 0;
    // Picture ids: the GPU's own, plus pict_base_ (the highest id given out
    // when the device was last made: ids at or below it are of a device
    // gone). pict_top_: the highest given out.
    u32 pict_base_ = 0, pict_top_ = 0;
    u32 pict_gpu(u32 id) const { return id > pict_base_ ? id - pict_base_ : 0; }
    u32 pict_ours(u32 gpu_id);
    BlitGpu* make_gpu(void* surface, std::string* why);
    // The frame description, kept from frame to frame (it is 390 KB, most
    // of it 4096 pictures: made afresh each frame, writing it cost more than
    // the layout), and of each array how much the last frame used, which is
    // all that is set back to as it starts before the next layout.
    std::unique_ptr<FrameDesc> fd_ = std::make_unique<FrameDesc>();
    u32 fd_views_ = kMaxViews, fd_popups_ = kMaxPopups, fd_pictures_ = kMaxPictures;
    void fd_reset();
    std::vector<PictureDraw> sorted_;  // (the frame's pictures, in the order of the popups they go after)
    bool software_ = false;
    std::string gpu_failed_;
    int off_w_ = 0, off_h_ = 0;
    AnchorCache anchors_;
    GuideCache guides_;
    // A frame's uniform blocks and draws, kept from frame to frame for their memory.
    std::vector<u8> uniforms_;
    std::vector<BlitGpuDraw> draws_;
    std::vector<u8> lit_rows_;     // per popup row: has it a lit cell (see draw())
    bool acquired_ = false;
    int images_ = 0;
    int acq_w_ = 0, acq_h_ = 0;
    BlitGpuTimes acq_times_{};
};

}  // namespace blit

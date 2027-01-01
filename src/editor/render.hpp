#pragma once
// The renderer: draws a frame (frame.hpp) as cells and a few draws. Each
// draw is a triangle that covers the window, cut to a rectangle, whose
// fragment shader reads the cells and the glyph atlas. The GPU behind it is
// Metal on Apple's systems and Vulkan elsewhere (gpu.h); SDL has the window.
// (SDL_Window: SDL_video.h, small, rather than all of SDL.)
#include <SDL3/SDL_video.h>

#include <functional>
#include <memory>
#include <span>
#include <unordered_map>
#include <string>
#include <vector>

#include "buffer.hpp"
#include "font.hpp"
#include "frame.hpp"
#include "gpu.h"
#include "grid.hpp"

namespace blit {

class PaintLog;

class Renderer {
public:
    // (Renderer::kDrawn and the rest: frame.hpp.)
    using Result = FrameResult;
    using enum FrameResult;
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
    // How many frames init()'s window has been given, and those that have
    // reached the screen since the last call (gpu.h).
    u64 presented() const;
    std::span<const BlitGpuShown> shown();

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

#if BLIT_DEV
    // Each frame from now on also as what it drew and where its clicks go,
    // in `log` (paintindex.hpp); null: no longer. Kept beside the draws,
    // from the frame's description before it is made into them.
    void keep_paint(PaintLog* log) { paint_ = log; }
#endif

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
#if BLIT_DEV
    PaintLog* paint_ = nullptr;
    // (This frame's: what each view, box and picture is in the index, a picture by its turn to be drawn.)
    std::vector<int> paint_views_, paint_boxes_, paint_pictures_;
    void note_paint(Font& font, const FrameDesc& fd, const u32* cells, const u32* view_base, int w, int h);
#endif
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
    BlitGpuShown shown_[16];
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

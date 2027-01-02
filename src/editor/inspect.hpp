#pragma once
// The inspector (milestone 9): a picture read as data (texdata.hpp: OpenEXR,
// Radiance HDR, PFM, NumPy's .npy, PNG of any depth; other pictures as the
// system reads them) shown in an image tab, which it takes the place of the
// store's picture in (imagetabs.cpp asks it). The file is read on a thread
// of its own; then what is on show is made into tiles through the display
// transform (texture_transform), each tile a texture of its own made once
// and then made again in place (Renderer::image_update) when the view
// changes: a channel, the exposure, the range, the colour map, sRGB's curve,
// the NaN marks.
//
// Two pictures compared (another file, or a picture's version in git): A
// and B flipped between, their difference (|B − A|, or signed), a swipe
// between them at the mouse, and the error figures (MSE, PSNR, the largest
// difference, how many pixels differ).
//
// From a remote kernel, only what is on show is fetched: the whole array
// at a coarse step first (its overview, each texel standing for step × step
// pixels), then, zoomed in, the part on show at the step it is drawn at,
// drawn over it; each a .npy on the kernel's machine, read as any file there.
//
// Tiles are kTile texels a side, of the picture at a step (every step'th
// pixel each way, a power of two) chosen so that a texel is drawn at least a
// pixel wide: zoomed out, a coarser step; zoomed in, step 1, each texel a
// square. Their textures are the Tiles', which the image tabs own (so that
// they are let go of before the renderer is), not the view's.
#include <SDL3/SDL_events.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "texdata.hpp"

namespace blit {

class Renderer;
struct FrameDesc;

// A view's textures: the image tabs keep each, and let go of one's
// textures once no view has it.
struct InspectTiles {
    static constexpr int kTile = 512;
    struct Tile {
        int which = 0;                  // of A, B or their difference (0, 1, 2; 3 A marked; 4 a remote part)
        int step = 1, tx = 0, ty = 0;  // which: of the picture at `step`, the (tx, ty)th
        int w = 0, h = 0;               // texels (fewer at the picture's right and bottom edges)
        u32 image = 0;
        u64 gen = 0;    // the view it was made for
        u64 drawn = 0;  // the last frame it was drawn in
    };
    std::vector<Tile> tiles;
    Tile bars[2];  // the colour bars' (Inspect::scales), each made for the view `gen`
    u64 made = 0, updated = 0;  // textures made, and made again in place (for the tests)
    u32 device_gen = 0;         // (the renderer's device they are on)
    void drop(Renderer& gpu);
};

// A picture's file read as data: by texdata's readers, else (another
// picture: a JPEG, an 8-bit PNG) as the system reads it, in [0, 1].
bool inspect_read(const std::string& path, TextureData* out, std::string* why);

// An array in a remote kernel: its size and range (every channel's), its
// overview's step, and how a part of it is asked for (rows y0 to y1 and
// columns x0 to x1, every step'th): done given the part's .npy (a path blit
// reads), or why not, on the main thread.
struct InspectRemote {
    int w = 0, h = 0, channels = 1;
    float lo = 0, hi = 0;
    int step = 1;
    using Done = std::function<void(const std::string& path, const std::string& why)>;
    std::function<void(int y0, int y1, int x0, int x1, int step, Done done)> fetch;
};

class Inspect : public std::enable_shared_from_this<Inspect> {
public:
    enum State { kReading, kReady, kFailed };

    explicit Inspect(std::string path);  // read from now, on a thread of its own ("": until compare())
    Inspect(std::string overview, InspectRemote remote);  // a remote kernel's array: its overview read, its parts fetched as they come on show
    void reread();                       // (its file changed on disk)

    // Compared from now: A and B read (each on a thread of its own), named
    // as the bottom row calls them ("HEAD", "now"). A may be the picture it
    // has; failed(why) where a side could not be had.
    void compare(std::string a, std::string b, std::string name_a, std::string name_b);
    void failed(std::string why);
    void beside();  // (compared: shown side by side from the start)
    void alone(std::string path);        // (one that was to be compared, and has nothing to be compared with)

    // On the main thread: true when a read has finished since the last call.
    bool sync();
    State state() const { return state_; }
    bool busy() const { return state_ == kReading || (comparing() && !compared_) || asked_; }
    const TextureData& data() const { return *a_.data; }
    const std::string& error() const { return error_; }
    const std::string& path() const { return path_; }
    u64 stamp() const { return stamp_; }
    bool comparing() const { return !b_path_.empty(); }

    // The view, and its keys: false where the key is not one of them.
    bool key(SDL_Keycode k, bool shift);
    const TextureView& view() const { return view_; }
    enum Range { kDataRange, kShownRange };  // the data's (or the channel's), or the part on show's
    enum Show { kA, kB, kAbsolute, kSigned, kSwipe, kThreshold, kSide };
    Show show() const { return show_; }
    // Compared: the pixels whose difference (in any channel) is larger than
    // t marked over A dimmed; how many there are.
    bool can_threshold() const { return compared_ && diff_ && diff_->why.empty(); }
    float threshold() const { return threshold_; }
    void set_threshold(float t);
    void unset_threshold();
    // Its width as laid out: side by side, A and B with a gap between.
    int width() const;
    int height() const;
    void hover_at(int x, int y);  // the mouse at (x, y) of that width (-1: off it)

    // The tiles on show drawn: the picture at `scale` (window pixels to a
    // picture pixel) with its top left corner at (left, top), inside clip
    // (x0 y0 x1 y1), each tile drawn after `after` of the frame's popups.
    void draw(Renderer& gpu, FrameDesc& fd, double scale, double left, double top, const int clip[4], u32 after, u64 frame);
    // The scales the colour map (viridis, or grey) is read by: of the one
    // channel shown, the values at its ends; two where A and B are both on
    // show, each over its own range (A's first). None for colours, or marks.
    struct Scale {
        int which = 0;  // (of A, B or their difference)
        float lo = 0, hi = 0;
    };
    std::vector<Scale> scales() const;
    // The bar of one of them (the at'th), its most at the top, over rect
    // (x0 y0 x1 y1), drawn after `after` of the frame's popups.
    void draw_scale(Renderer& gpu, FrameDesc& fd, const Scale& scale, size_t at, const int rect[4], u32 after);
    // What is on show, whole, a pixel to each of the picture's (a remote
    // kernel's array: its overview): made on any thread, its colours
    // multiplied by alpha (picture.h).
    std::function<void(std::vector<u8>* rgba, int* w, int* h)> whole() const;
    std::shared_ptr<InspectTiles> tiles() const { return tiles_; }
    int step() const { return step_; }
    // The last draw's work (for the benchmark): tiles made, the transform's
    // time (on its threads, waited for) and the uploads' (image_add or
    // image_update for each, on this thread; the GPU's copy not waited for).
    struct Timing {
        u32 tiles = 0;
        double transform_ms = 0, upload_ms = 0;
        u64 texels = 0;
    };
    const Timing& timing() const { return timing_; }

    // The picture's pixel under the mouse (-1: none): its value on the
    // bottom row, and where a swipe divides A from B.
    int hover_x = -1, hover_y = -1;
    std::string under() const;    // "12,40   R 0.25 G 1.5 B 0", of what is shown there (A and B both, compared)
    std::string status() const;   // the view's state, "R   exposure +1   0 … 2.5   viridis"
    std::string figures() const;  // compared: "MSE 1.2e-05   PSNR 49.1 dB   largest 0.0039   12 of 4096 pixels differ"
    std::string dump() const;     // (the tests)

private:
    // A picture read (or being read), and its channels' ranges.
    struct Read {
        std::atomic<bool> done{false};
        TextureData t;
        std::string why;
        bool ok = false;
        float lo[4] = {}, hi[4] = {};
    };
    struct Side {
        std::string path;
        std::shared_ptr<Read> read;
        std::shared_ptr<const TextureData> data;
        float lo[4] = {}, hi[4] = {};
        bool take();  // a read finished: its picture taken (false: not yet)
    };
    static std::shared_ptr<Read> start_read(const std::string& path);
    void start();
    void diff();  // A and B both read: their difference and its figures worked out (on a thread)
    void changed() { ++gen_; }
    const TextureData* shown_data(int which) const;
    int channel_of(const TextureData& t) const;
    int first_shown() const;  // (which of them is drawn, or is left of the swipe or the gap; 3: A marked)
    TextureView view_of(int which) const;  // (the view as the transform has it, over that one's range)

    std::string path_;
    u64 stamp_ = 0;
    Side a_, b_;
    std::string b_path_, name_a_ = "A", name_b_ = "B";
    std::string error_;
    State state_ = kReading;
    // Compared: B − A (each value), its range, and the figures.
    struct Diff {
        std::atomic<bool> done{false};
        TextureData d;
        float most = 0;  // the largest |B − A|
        double mse = 0, psnr = 0;
        u64 differ = 0, pixels = 0;
        std::string why;  // (not the same size)
    };
    std::shared_ptr<Diff> diff_;
    bool compared_ = false;
    bool range_moved_ = false;  // the range on show found another as it was drawn: what says it is drawn again
    TextureView view_;
    Range range_ = kDataRange;
    Show show_ = kA;
    float shown_lo_ = 0, shown_hi_ = 1;  // the part on show's range, as last drawn
    float threshold_ = 0;
    u64 past_ = 0;      // pixels past it
    int hover_side_ = 0;  // side by side: the mouse over B
    // A remote kernel's array: the part on show fetched (where it starts in
    // the whole, and its step), the one asked for, and how many fetched.
    std::shared_ptr<InspectRemote> remote_;
    Side part_;
    int part_x_ = 0, part_y_ = 0, part_step_ = 1;
    int asked_x_ = 0, asked_y_ = 0, asked_step_ = 1;
    bool asked_ = false, part_new_ = false, part_failed_ = false;
    u32 parts_ = 0;
    void want_part(double scale, double left, double top, const int clip[4]);
    u64 gen_ = 1;
    int step_ = 1;
    Timing timing_;
    std::shared_ptr<InspectTiles> tiles_ = std::make_shared<InspectTiles>();
};

}  // namespace blit

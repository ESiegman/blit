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
// Tiles are kTile texels a side, of the picture at a step (every step'th
// pixel each way, a power of two) chosen so that a texel is drawn at least a
// pixel wide: zoomed out, a coarser step; zoomed in, step 1, each texel a
// square. Their textures are the Tiles', which the image tabs own (so that
// they are let go of before the renderer is), not the view's.
#include <SDL3/SDL.h>

#include <atomic>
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
        int which = 0;                  // of A, B or their difference (0, 1, 2)
        int step = 1, tx = 0, ty = 0;  // which: of the picture at `step`, the (tx, ty)th
        int w = 0, h = 0;               // texels (fewer at the picture's right and bottom edges)
        u32 image = 0;
        u64 gen = 0;    // the view it was made for
        u64 drawn = 0;  // the last frame it was drawn in
    };
    std::vector<Tile> tiles;
    u64 made = 0, updated = 0;  // textures made, and made again in place (for the tests)
    void drop(Renderer& gpu);
};

// A picture's file read as data: by texdata's readers, else (another
// picture: a JPEG, an 8-bit PNG) as the system reads it, in [0, 1].
bool inspect_read(const std::string& path, TextureData* out, std::string* why);

class Inspect {
public:
    enum State { kReading, kReady, kFailed };

    explicit Inspect(std::string path);  // read from now, on a thread of its own ("": until compare())
    void reread();                       // (its file changed on disk)

    // Compared from now: A and B read (each on a thread of its own), named
    // as the bottom row calls them ("HEAD", "now"). A may be the picture it
    // has; failed(why) where a side could not be had.
    void compare(std::string a, std::string b, std::string name_a, std::string name_b);
    void failed(std::string why);

    // On the main thread: true when a read has finished since the last call.
    bool sync();
    State state() const { return state_; }
    bool busy() const { return state_ == kReading || (comparing() && !compared_); }
    const TextureData& data() const { return *a_.data; }
    const std::string& error() const { return error_; }
    const std::string& path() const { return path_; }
    u64 stamp() const { return stamp_; }
    bool comparing() const { return !b_path_.empty(); }

    // The view, and its keys: false where the key is not one of them.
    bool key(SDL_Keycode k, bool shift);
    const TextureView& view() const { return view_; }
    enum Range { kDataRange, kShownRange };  // the data's (or the channel's), or the part on show's
    enum Show { kA, kB, kAbsolute, kSigned, kSwipe };
    Show show() const { return show_; }

    // The tiles on show drawn: the picture at `scale` (window pixels to a
    // picture pixel) with its top left corner at (left, top), inside clip
    // (x0 y0 x1 y1), each tile drawn after `after` of the frame's popups.
    void draw(Renderer& gpu, FrameDesc& fd, double scale, double left, double top, const int clip[4], u32 after, u64 frame);
    std::shared_ptr<InspectTiles> tiles() const { return tiles_; }
    int step() const { return step_; }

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
    TextureView view_;
    Range range_ = kDataRange;
    Show show_ = kA;
    float shown_lo_ = 0, shown_hi_ = 1;  // the part on show's range, as last drawn
    u64 gen_ = 1;
    int step_ = 1;
    std::shared_ptr<InspectTiles> tiles_ = std::make_shared<InspectTiles>();
};

}  // namespace blit

#pragma once
// The image tabs: each a picture in a tab of its own (imagetabs.cpp), its
// picture the store's (picturestore.hpp). This is what they show and what
// they are asked; the app around them (appimage.cpp) has the tabs, the
// splits and the main loop, and is the Host: what they ask of it.
//
// A tab's view (ImageView) is the app's to keep, with its tab; it is opaque
// to it, and given back here to be drawn and asked.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "askanswer.hpp"
#include "common.hpp"
#include "look.hpp"

namespace blit {

class PictureStore;
class Renderer;
class Inspect;
struct InspectTiles;
struct InspectRemote;
struct FrameDesc;
struct ImageView;
struct PictureInfo;

// A picture to be put on the clipboard: a PNG's bytes, or why not.
struct PictureCopy {
    std::string png, why;
    int w = 0, h = 0;
};

class ImageTabs {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual float scroll_lines() = 0;  // lines a notch of the mouse wheel
        // A value typed (the inspector's threshold): answer(text), or nothing if it is let go.
        virtual void ask(const std::string& prompt, const std::string& typed, AskTake answer) = 0;
        // The picture put on the clipboard (y, Cmd+C): `make` gives it on a worker.
        virtual void copy(std::function<bool(std::stop_token, PictureCopy*)> make) = 0;
    };

    ImageTabs(Host& host, PictureStore& store, Renderer& gpu);
    ~ImageTabs();

    static bool is_picture_path(std::string_view path);  // a picture's file (not an SVG's: it is text)
    static bool is_svg_path(std::string_view path);
    // A picture read as data, shown in the inspector (inspect.hpp): OpenEXR,
    // Radiance HDR, PFM, NumPy's .npy, and a 16-bit PNG here (its header read).
    static bool is_data_path(const std::string& full);

    // A view of the picture at `full` (asked of the store now); `source`:
    // the text tab it shows the picture of (an SVG's), or 0.
    std::shared_ptr<ImageView> open(const std::string& full, u64 source = 0);
    // A view of the picture at `full` read as data (the inspector).
    std::shared_ptr<ImageView> open_data(const std::string& full);
    std::shared_ptr<ImageView> open_remote(const std::string& overview, InspectRemote remote);  // (a remote kernel's array: inspect.hpp)
    static bool is_data(const ImageView& v);
    static const Inspect* inspect(const ImageView& v);  // its inspector (null: a picture's tab)
    // Two pictures compared in one (A, then B: "HEAD", "now"): both read
    // from now, or (a or b empty) once compare() is told where they are, or
    // compare_failed() why one cannot be had (git could not give it).
    std::shared_ptr<ImageView> open_compare(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b);
    static void compare(ImageView& v, const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b);
    static void beside(ImageView& v);  // (the two side by side from the start)
    static void compare_failed(ImageView& v, const std::string& why);
    // One picture where two were to be compared: there is no other (a file added, or taken away).
    static void alone(ImageView& v, const std::string& full);
    // The inspectors' reads taken in (true where one finished: drawn again),
    // whether one is still reading, and their files looked at again (one
    // changed on disk: read again).
    bool sync();
    bool busy() const;
    void recheck();
    // The mouse over a view (not held), for the pixel under it (its place and
    // values, on the bottom row; not in a view with a bottom row of its own):
    // true where that changed.
    bool hover(ImageView& v, float px, float py);
    static const std::string& path(const ImageView& v);
    // The view shows another picture from now (a drawing made again: a
    // schematic with another cell lit), its zoom and place kept.
    static void repoint(ImageView& v, const std::string& full);
    static u64 source(const ImageView& v);
    static void name(ImageView& v, std::string name);  // what its bottom row calls it (else its file's name)
    // The view centred on a point of the picture (fx, fy: 0 to 1 across it),
    // zoomed in to `zoom` (pixels of the window to one of the picture) if it
    // is further out than that.
    static void center(ImageView& v, double fx, double fy, double zoom);
    // A picture blit drew of its own (a diagram) at `per` of its pixels to a
    // point: its 100% (the bottom row's, 1's) is that size, its words' own.
    // Fitted to the tab, never made smaller than `least` of it (0: as small
    // as it takes), the rest of a wide one a drag or a key away; its top left
    // shown first (the first time).
    static void drawn(ImageView& v, double per, double least);
    // The picture is another size from now (was w by h, its pixels), what was
    // at a point of it now dx, dy further: what the view shows stays there.
    static void resized(ImageView& v, int was_w, int was_h, int w, int h, double dx, double dy);
    // A point of the picture (0 to 1 across it) in view from when it is next
    // drawn, at the scale it then has: the picture centred on it if it is not.
    static void reveal(ImageView& v, double fx, double fy);
    // A view's own bottom row (a schematic's, the treemap's): what it says of
    // what is shown, and the view's keys ({"h j k l", "move"}), in place of a
    // picture's size and its zoom's keys. Nothing given: a picture's.
    static void footer(ImageView& v, std::string info, std::vector<std::pair<std::string, std::string>> hints);

    // The views on show, each where its tab is, drawn in frame `frame`.
    struct Placed {
        ImageView* view;
        int x, y, w, h;
    };
    void layout(std::span<const Placed> on_show, FrameDesc& fd, u64 frame);
    static bool hit(const ImageView& v, int px, int py);  // (in pixels: as last laid out)
    // The point of the picture (its own pixels, from its top left) at a point
    // of the window (in pixels), as last drawn; false before it is drawn.
    static bool picture_at(const ImageView& v, float px, float py, double* ix, double* iy);
    static bool window_at(const ImageView& v, double ix, double iy, float* px, float* py);  // (the other way)

    // What it is asked: a key (whether it took it: its text is not typed
    // after it), the mouse (in pixels).
    bool key(ImageView& v, const SDL_KeyboardEvent& k);
    // The picture whole, copied (Host::copy): a file's at its own size, an
    // SVG's as large as it is shown, a drawing blit made as it is, the
    // inspector's as its view shows it. False: there is none to copy yet.
    bool copy(ImageView& v);
    void wheel(ImageView& v, const SDL_MouseWheelEvent& e, float mx, float my, SDL_Keymod mod);
    void pinch(ImageView& v, float by, float mx, float my);
    void mouse_down(ImageView& v, const SDL_MouseButtonEvent& b, float px, float py);
    static bool held(const ImageView& v);  // the mouse pressed on it, moving the picture
    void mouse_motion(ImageView& v, float px, float py);
    static void mouse_up(ImageView& v);

    std::string dump(ImageView& v, const std::string& what = {});  // (the tests: the tab as they see it; "under": the pixel under the mouse; "bar": its colour bars)

private:
    // The pixels of the ordinary picture the mouse is over (or was last):
    // one picture's at a time, read on a thread the first time.
    struct PixelRead;
    std::string under(ImageView& v, const PictureInfo& p);
    std::shared_ptr<PixelRead> pixels_;
    Host& host_;
    PictureStore& store_;
    Renderer& gpu_;
    std::vector<std::weak_ptr<Inspect>> inspects_;
    std::vector<std::shared_ptr<InspectTiles>> tiles_;  // (each inspector's textures: let go of here once it is gone)
};

}  // namespace blit

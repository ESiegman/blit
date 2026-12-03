#pragma once
// The image tabs: each a picture in a tab of its own (imagetabs.cpp), its
// picture the store's (picturestore.hpp). This is what they show and what
// they are asked; the app around them (appimage.cpp) has the tabs, the
// splits and the main loop, and is the Host: what they ask of it.
//
// A tab's view (ImageView) is the app's to keep, with its tab; it is opaque
// to it, and given back here to be drawn and asked.
#include <SDL3/SDL.h>

#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "common.hpp"
#include "look.hpp"

namespace blit {

class PictureStore;
struct FrameDesc;
struct ImageView;

class ImageTabs {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual float scroll_lines() = 0;  // lines a notch of the mouse wheel
    };

    ImageTabs(Host& host, PictureStore& store);

    static bool is_picture_path(std::string_view path);  // a picture's file (not an SVG's: it is text)
    static bool is_svg_path(std::string_view path);

    // A view of the picture at `full` (asked of the store now); `source`:
    // the text tab it shows the picture of (an SVG's), or 0.
    std::shared_ptr<ImageView> open(const std::string& full, u64 source = 0);
    static const std::string& path(const ImageView& v);
    // The view shows another picture from now (a drawing made again: a
    // schematic with another cell lit), its zoom and place kept.
    static void repoint(ImageView& v, const std::string& full);
    static u64 source(const ImageView& v);
    static void name(ImageView& v, std::string name);  // what its bottom row calls it (else its file's name)

    // The views on show, each where its tab is, drawn in frame `frame`.
    struct Placed {
        ImageView* view;
        int x, y, w, h;
    };
    void layout(std::span<const Placed> on_show, FrameDesc& fd, u64 frame);
    static bool hit(const ImageView& v, int px, int py);  // (in pixels: as last laid out)

    // What it is asked: a key (whether it took it: its text is not typed
    // after it), the mouse (in pixels).
    bool key(ImageView& v, const SDL_KeyboardEvent& k);
    void wheel(ImageView& v, const SDL_MouseWheelEvent& e, float mx, float my, SDL_Keymod mod);
    void pinch(ImageView& v, float by, float mx, float my);
    void mouse_down(ImageView& v, const SDL_MouseButtonEvent& b, float px, float py);
    static bool held(const ImageView& v);  // the mouse pressed on it, moving the picture
    void mouse_motion(ImageView& v, float px, float py);
    static void mouse_up(ImageView& v);

    std::string dump(const ImageView& v);  // (the tests: the tab as they see it)

private:
    Host& host_;
    PictureStore& store_;
};

}  // namespace blit

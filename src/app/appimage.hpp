#pragma once
// Pictures (appimage.cpp): the store (picturestore.hpp) that reads image files
// and puts them on the GPU, made when one is first asked for, and the image
// tabs (imagetabs.hpp) it shows them in: an image file's tab, a picture read
// as data (the inspector), a remote kernel's array, two pictures compared, an
// SVG's picture beside its text; the keys, the wheel, a pinch and the mouse
// given to them. The Markdown preview, notebooks and the features' own
// pictures (a schematic, a placed design, a live figure) are drawn from the
// same store. A feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>

#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;

class ImagesFeature {
public:
    ImagesFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools,
                  FrameAccess& frame, LayoutAccess& layout, InputAccess& input, ViewAccess& views);
    ~ImagesFeature();
    ImagesFeature(const ImagesFeature&) = delete;
    ImagesFeature& operator=(const ImagesFeature&) = delete;

    // A picture by its path (a file here or on another machine, or a name
    // made() gave one): as far as it has been read (asked for if it was
    // not); one made of pixels, under a name; those made that `named` says
    // yes to let go of (how many were); its GPU image at a size, for the
    // frame being drawn (0: not yet).
    const PictureInfo* get(const std::string& path);
    const PictureInfo* made(const std::string& name, const u8* rgba, int w, int h, bool opaque = false);
    size_t unmade(const std::function<bool(const std::string&)>& named);
    u32 gpu(const std::string& path, double w, double h);

    // A view of a picture, for a tab of a feature's own; two compared (A, B).
    std::shared_ptr<ImageView> view(const std::string& name);
    std::shared_ptr<ImageView> compare_view(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b);

    // An image file in a tab of its own (data: read as data, in the
    // inspector, inspect.hpp); a remote kernel's array, its overview with
    // its parts fetched as they come on show; Cmd+Shift+V on an SVG: its
    // picture beside it (or back to its text); "Compare the picture with
    // another…".
    bool open(const std::string& full, bool data = false);
    bool open_remote(const std::string& overview, InspectRemote remote);
    void svg_preview();
    void copy();  // "Copy the picture"
    void compare_pick();

    // What the store has read taken in (and the pictures made again on a
    // new device); a frame drawn (no animation on show in it: its timer let
    // go); the files looked at again; whether a picture is still being
    // read; a count that goes up whenever one has been (or could not be);
    // until none is being read (40 s at most); let go of (before the
    // renderer goes).
    void sync();
    void drawn();
    void recheck();
    bool busy() const;
    u64 gpu_bytes() const;  // the pictures on the GPU, about (the performance HUD)
    u64 gen() const;
    void wait();
    void gone();

    // The image tabs on show drawn (the pictures nobody has drawn for a
    // minute let go of, those of open image tabs kept); the keys, the
    // wheel, a pinch and the mouse, for the one they are for; the one in
    // front (the first there is), as the tests see it.
    void layout(FrameDesc& fd);
    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool pinch(float by);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(const SDL_MouseMotionEvent& m);
    void mouse_up();
    std::string dump(const std::string& what = {});  // ("under": the pixel under the mouse; "bar": its colour bars)

private:
    struct Pictures;
    Pictures& pictures();
    Doc* hit(int px, int py, Pane** split);  // the image tab in front of its split under a point (null: none)
    void tab_open(const std::string& full, std::shared_ptr<ImageView> view);

    BufferAccess& docs_;

    PanelHost& panels_;

    TaskRunner& tasks_;

    Status& status_;

    Workspace& workspace_;

    HdlAccess& hdl_tools_;

    FrameAccess& frame_;

    LayoutAccess& layout_;

    InputAccess& input_;

    ViewAccess& views_;
    std::shared_ptr<Pictures> pictures_;
};

}  // namespace blit

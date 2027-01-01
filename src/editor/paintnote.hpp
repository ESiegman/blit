#pragma once
// What the painters tell the inspector of blit's own interface beyond what
// they draw (paintindex.hpp): where a click does something, for whoever
// drew the thing to say beside it. It is for the frame being laid out, and
// only while the inspector is on (FrameDesc::noting); in a Release build it
// is nothing at all.
//
// The line kept is the caller's, so a helper that lays out a control for
// others takes `PaintSite at = PaintSite::current()` and hands it on.
#include <string>
#include <string_view>

#include "frame.hpp"
#include "paintindex.hpp"
#include "paintsite.hpp"

namespace blit {

// A region of the window (pixels; kept inside `in` where it has any room)
// that `part` of the window does something at: what it is, and which.
inline void paint_hit([[maybe_unused]] const FrameDesc& fd, [[maybe_unused]] PaintPart part, [[maybe_unused]] const PaintRect& r, [[maybe_unused]] std::string_view name,
                      [[maybe_unused]] std::string_view detail = {}, [[maybe_unused]] const PaintRect& in = {}, [[maybe_unused]] PaintSite at = PaintSite::current()) {
#if BLIT_DEV
    if (fd.noting) fd.noting->hit({.bounds = r, .shown = in, .part = part, .name = std::string(name), .detail = std::string(detail), .at = at, .layer = fd.popup_count, .area = false});
#endif
}
// The ground of a whole part, which takes the clicks its controls do not.
inline void paint_ground([[maybe_unused]] const FrameDesc& fd, [[maybe_unused]] PaintPart part, [[maybe_unused]] const PaintRect& r, [[maybe_unused]] std::string_view name,
                         [[maybe_unused]] PaintSite at = PaintSite::current()) {
#if BLIT_DEV
    if (fd.noting) fd.noting->hit({.bounds = r, .shown = {}, .part = part, .name = std::string(name), .detail = {}, .at = at, .layer = fd.popup_count, .area = true});
#endif
}

// The rows of a box that have anything in them (before its words are drawn
// in the UI face), each `name` with its words for its detail.
inline void paint_rows([[maybe_unused]] const FrameDesc& fd, [[maybe_unused]] PaintPart part, [[maybe_unused]] const Popup& box, [[maybe_unused]] int row_h, [[maybe_unused]] std::string_view name,
                       [[maybe_unused]] u32 from = 0, [[maybe_unused]] u32 to = ~0u, [[maybe_unused]] PaintSite at = PaintSite::current()) {
#if BLIT_DEV
    if (!fd.noting || !box.cells) return;
    for (u32 r = from; r < box.rows && r < to; ++r) {
        bool any = false;
        for (u32 c = 0; c < box.cols && !any; ++c) any = (box.cells[static_cast<size_t>(r) * box.cols + c] & 0xFFFF) > ' ';
        if (!any) continue;
        const int y = box.y + box.pad_y + static_cast<int>(r) * row_h;
        paint_hit(fd, part, {box.x, y, box.x + box.w, y + row_h}, name, "row " + std::to_string(r), {box.x, box.y, box.x + box.w, box.y + box.h}, at);
    }
#endif
}

}  // namespace blit

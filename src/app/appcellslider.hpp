#pragma once
// Sliders in cells (cellslider.hpp): a number that a comment gives a range
// ("n = 5  # @slider 0..10") has a slider after its line, in a notebook, a
// "# %%" file and a note alike. Moving it writes the number in the code and
// runs the cell again, with the last number once its kernel is free. A
// feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "cellslider.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "status.hpp"

namespace blit {

class NotebookFeature;
class NoteRunFeature;
struct FrameDesc;

class CellSliderFeature {
public:
    CellSliderFeature(BufferAccess& docs, FrameAccess& frame, Status& status, NotebookFeature& notebooks, NoteRunFeature& notes);

    void marks(FrameDesc& fd);  // (each frame, before what else is said after the cells' lines) room kept for each on show
    void paint(FrameDesc& fd);  // and once all of that is there, each drawn in it
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(const SDL_MouseMotionEvent& m);
    void mouse_up();
    void tick();  // the cells whose numbers have changed run again, once their kernels are free

    void make();         // the number on the cursor's line made a slider
    void step(int way);  // the slider on the cursor's line (else its cell's first) a step up or down

    bool settled() const { return due_.empty(); }  // (the tests)
    // (the tests: "LINE,FROM,TO[,STEPS]", parts of its length, as the mouse events `send` hands on)
    void slide_for_test(const std::string& how, const std::function<void(u32 type, float x, float y)>& send) const;
    std::string dump() const;                      // (the tests: each on show, "LINE NAME=VALUE X0 X1 Y", in window coordinates)

private:
    struct Hit {
        u64 doc = 0, line = 0;
        CellSlider slider;
        int x = 0, y = 0, w = 0, h = 0, knob = 0;  // (pixels)
    };
    struct Due {
        u64 line = 0;
        std::string name;
    };
    // A document's sliders, as of a revision of its text.
    struct Seen {
        u64 revision = ~0ull;
        std::map<u64, std::optional<CellSlider>> lines;  // (those looked at)
    };
    const CellSlider* at_line(Doc& d, u64 line);
    static i64 column(const GridSpec& g, u32 row, const GridNote& n);
    bool find(Doc& d, Due* at, CellSlider* out);
    bool put(Doc& d, Due* at, double value, u64 point);
    void drag_to(float x);

    BufferAccess& docs_;
    FrameAccess& frame_;
    Status& status_;
    NotebookFeature& notebooks_;
    NoteRunFeature& notes_;
    std::map<u64, Seen> seen_;
    std::vector<GridNote> marks_[kMaxViews];
    std::vector<u32> blank_;
    std::vector<Hit> hits_;
    struct Drag {
        Hit hit;
        Due at;
        u64 point = 0;  // the text's save point before it: all of a drag is one step to undo
    };
    std::optional<Drag> drag_;
    std::map<u64, std::vector<Due>> due_;  // (by document)
};

}  // namespace blit

#pragma once
// Colours in code (appcolour.cpp, over colourvalue.hpp): each one on show
// underlined in itself, what the hover says of one, and "Pick a colour…". A
// feature of its own, through the parts of AppCore it takes.
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "layoutaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;
struct SDL_MouseButtonEvent;

namespace blit {

struct FrameDesc;

class ColourFeature {
public:
    ColourFeature(BufferAccess& docs, FrameAccess& frame, LayoutAccess& layout, Status& status, Workspace& workspace);
    ~ColourFeature();
    std::vector<std::string> hover(u64 off) const;  // (a colour there: its other forms and its contrast)
    void marks(FrameDesc& fd);                      // the colours on show, underlined in themselves

    // The picker: open over the text until Enter or Esc; it has the
    // keyboard and the mouse then.
    void pick();
    bool open() const;
    void layout(int w, int h, FrameDesc& fd);
    bool key(const SDL_KeyboardEvent& k);
    bool text(const char* typed);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(float x, float y);
    bool mouse_up();
    std::string dump() const;        // (the tests: what the picker shows)
    std::string places() const;  // (tests: where the picker's parts are)
    std::string swatches() const;    // (the tests: the colours last underlined, line:column=colour)

private:
    struct Picker;
    // A colour on show: the columns it is in.
    struct Swatch {
        u32 col0 = 0, col1 = 0;
        float rgba[4] = {};
    };
    // A split's, by line, while its text is the same.
    struct Seen {
        u64 doc = 0, revision = ~0ull;
        std::unordered_map<u64, std::vector<Swatch>> lines;
    };
    void close();
    void step(int dx, int dy, bool far);
    void drag_to(int px, int py);
    void set_format(size_t which);
    void against_ask();
    void type_ask();
    void write();

    BufferAccess& docs_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    Status& status_;
    Workspace& workspace_;
    std::unique_ptr<Picker> picker_;
    std::string swatches_;
    std::unordered_map<const Pane*, Seen> seen_;
    std::optional<std::array<double, 4>> last_;  // the colour last written: a new one starts there
};

}  // namespace blit

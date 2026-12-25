#pragma once
// Graphics captures (appgraphics.cpp): RenderDoc's files in a Capture tab,
// the frame's draws and its resources, with a State tab beside it that shows
// everything set at the draw the cursor is on, and pictures. Nothing is
// played back, so no GPU is needed. A feature of its own, through the parts
// of AppCore it takes; gfxcapture.hpp and gfxframe.hpp read the files.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class UiPaint;
struct FrameDesc;
struct Theme;

class GraphicsFeature {
public:
    GraphicsFeature(BufferAccess& docs, PanelHost& panels, LayoutAccess& layout, TaskRunner& tasks, Status& status, Workspace& workspace, ViewAccess& views, FrameAccess& frame, InputAccess& input);
    ~GraphicsFeature();
    GraphicsFeature(const GraphicsFeature&) = delete;
    GraphicsFeature& operator=(const GraphicsFeature&) = delete;

    static bool opens(const std::string& path);  // (by its name)
    bool open(const std::string& path);
    void choose();  // "Open a graphics capture…"
    // "Show a GPU graph or a frame's commands as a diagram…": the capture's
    // in front, or the graph's a .dot file in front holds; else a file asked
    // for. And a node of that diagram followed: the capture's tab at that
    // event (false: it is closed).
    void graph();
    bool event_go(u64 tab, u32 event);
    void tick();    // (once a turn of the loop: the state of the draw the cursor is on)
    bool key(const SDL_KeyboardEvent& k);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font);  // (each frame) the pictures, over the lines kept for them
    bool busy() const { return busy_ > 0; }
    void to(const std::string& text);  // the tab in front's cursor on the first line with it (for tests)
    std::string dump() const;  // (the tests: the tab in front's lines, and its pictures)

private:
    struct View;
    struct Side;
    struct Shown;
    using Shared = std::shared_ptr<View>;
    Shared of_tab(u64 doc) const;
    void job(const Shared& v, std::function<std::function<void()>(std::stop_token)> work);
    void opened(const Shared& v);
    void commands(const Shared& v);
    void ask(const Shared& v, u32 event, u64 resource);
    void ask_next(const Shared& v);
    void fill(View& v, Side& s, i64 line);
    void go(const Shared& v, u32 event, bool on_the_way = false);  // (`on_the_way`: Backspace comes back from it)
    void step(const Shared& v, int by);
    void picture_other(const Shared& v, u64 of, bool level);
    void picture_open(const Shared& v, u64 of);
    void shader_open(const Shared& v, u64 of);
    void forget(View& v);
    BufferAccess& docs_;
    PanelHost& panels_;
    LayoutAccess& layout_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    ViewAccess& views_;
    FrameAccess& frame_;
    InputAccess& input_;
    std::vector<Shared> open_;
    std::string clip_;  // (what y y copied last: the tests')
    int busy_ = 0;
};

}  // namespace blit

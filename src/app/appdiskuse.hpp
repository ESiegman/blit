#pragma once
// "Show the disk use" (appdiskuse.cpp): the project folder's disk use as a
// treemap and a list, walked on a worker; a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class UiPaint;
struct FrameDesc;
struct Theme;

class DiskFeature {
public:
    DiskFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, TaskRunner& tasks, FrameAccess& frame, SessionAccess& session)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), tasks_(tasks), frame_(frame), session_(session) {}
    void open();
    bool key(const SDL_KeyboardEvent& k);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(const SDL_MouseMotionEvent& m);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the treemap, painted over its blank lines
    void stop();  // the walk under way, stopped (Escape in its tab; "Stop a background job")
    bool busy() const;
    std::string dump(const std::string& arg);
    void wait();

private:
    struct DiskUi;
    void scan();
    void fill(i64 at = -1);
    void zoom_to(u32 node);
    void act(u32 node);
    void trash(u32 node);
    void hover(u32 node);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    FrameAccess& frame_;
    SessionAccess& session_;
    std::shared_ptr<DiskUi> ui_;
};

}  // namespace blit

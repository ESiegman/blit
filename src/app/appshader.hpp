#pragma once
// A shader run live in a tab of its own (appshader.cpp): the picture it
// draws, compiled again each time its file (or one it takes in) is saved,
// the last one that worked kept on show while the text has an error, and
// what it wants given to it (sliders, colours, pictures, the time, the
// mouse) changed while it runs. It draws in a program of its own
// (shaderbox.hpp), which blit ends when a frame is overdue. A feature of
// its own, through the parts of AppCore it takes; shadermake.hpp compiles.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class UiPaint;
struct FrameDesc;
struct Theme;

class ShaderFeature {
public:
    ShaderFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame, LayoutAccess& layout);
    ~ShaderFeature();

    // The file in front run in a tab beside it (its tab shown, if it has one).
    void run();

    // Something is being compiled, loaded, or drawn for a change (not: the
    // next frame of one that moves).
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    void mouse_up(const SDL_MouseButtonEvent& b);
    void mouse_motion(const SDL_MouseMotionEvent& m);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the picture and the sliders
    std::string dump(const std::string& arg);  // (the tests)

private:
    struct Tab;
    using TabPtr = std::shared_ptr<Tab>;
    TabPtr front();
    void tidy();  // (closed tabs forgotten)
    void compile(const TabPtr& t);
    void watch(const TabPtr& t);
    void start(const TabPtr& t);
    void pump(const TabPtr& t);
    void draw(const TabPtr& t);
    void said(const TabPtr& t, const std::vector<std::string>& line);
    void loaded(Tab& t);
    void ended(const TabPtr& t, bool hung, const std::string& why);
    void problems(Tab& t, const std::string& output);
    void picture(const TabPtr& t, const std::string& input, const std::string& file);
    void change(const TabPtr& t, size_t input);
    void again(const TabPtr& t);
    void fill(Tab& t);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    std::map<u64, TabPtr> tabs_;  // (by their documents' numbers)
    int busy_ = 0;
};

}  // namespace blit

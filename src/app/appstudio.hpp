#pragma once
// The Pro Studio frame (appstudio.cpp): the toolbar along the top (the
// project, its branch, the activity field, the run chooser, Build, Run, Debug,
// Flash and Stop, Search everywhere, the layout's switches and the plugins'
// buttons), the tool window strips down the left and the right with their
// badges, the side panel's and the bottom panel's headers, the run chooser's
// and a Targets card's menus, the tooltips, and the chrome's popups' words in
// the UI face. A feature of its own, through the parts of AppCore it takes.
// (The frame's sizes and colours, which the rest of the window is laid out by,
// and a split's tab bar are App's: appchrome.cpp.)
#include <memory>
#include <string>

#include <SDL3/SDL_events.h>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "frameaccess.hpp"
#include "gitaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "scriptaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;
struct TextView;

class StudioFeature {
public:
    StudioFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo,
                  DebugAccess& debug, BoardAccess& board, ScriptAccess& scripts, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout,
                  InputAccess& input, SessionAccess& session);
    ~StudioFeature();
    StudioFeature(const StudioFeature&) = delete;
    StudioFeature& operator=(const StudioFeature&) = delete;

    // Drawn each frame: begun (the painter, its colours), the toolbar,
    // strips and headers (after the side panel is laid out), the chooser
    // and the tooltip over everything, and ended (the chrome popups' words).
    void studio_begin(int w, int h, FrameDesc& fd);
    void studio_layout(int w, int h, FrameDesc& fd);
    void studio_end_layout(int w, int h, FrameDesc& fd);
    void studio_end(int w, int h, FrameDesc& fd);
    // A ui_face doc's text (Settings), as a popup of its cells for the UI face.
    void ui_view_layout(FrameDesc& fd, const TextView& v);
    bool studio_mouse_down(const SDL_MouseButtonEvent& b);
    bool studio_mouse_motion(const SDL_MouseMotionEvent& m);
    bool studio_key(const SDL_KeyboardEvent& k);
    void studio_chooser(int which);  // the run chooser opened: 1 the task, 2 the target
    void studio_choose(int row);
    void studio_card_menu(size_t card, int x, int y);  // a Targets card's menu, hung from (x, y)
    void studio_tool(int tool);  // a strip's tool shown or hidden
    std::string studio_dump();   // (tests) what the toolbar shows

    // App's find box's modes and right strip's tools, as App numbers them (appcore.cpp checks).
    enum : int { kBoxFolder = 4, kBoxAll = 10 };
    enum : int { kRightOutline = 1, kRightHistory = 2, kRightMessages = 3 };

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    GitAccess& repo_;
    DebugAccess& debug_;
    BoardAccess& board_;
    ScriptAccess& scripts_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    struct Studio;
    std::shared_ptr<Studio> studio_;
    void ui_cells(FrameDesc& fd);
    int win_w();
    int win_h();
};

}  // namespace blit

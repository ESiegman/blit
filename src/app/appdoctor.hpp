#pragma once
// "Show the toolchains and PATH" (appdoctor.cpp): the compilers, debuggers
// and build tools blit's programs would run, their versions and those
// that disagree, those that are not there (each with an Install where blit
// has a way), and what PATH's and the library paths' folders hide of each
// other (toolchains.hpp), in a tab; a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL.h>

#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "layoutaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "toolchains.hpp"
#include "workspace.hpp"

namespace blit {

class Font;

// The report on this machine and the project at `root`, for the tab and for
// blit --doctor: the same programs absent, the same ones to install. A
// worker's: it runs the programs it finds.
ToolchainReport doctor_report(const std::string& root);

class DoctorFeature {
public:
    DoctorFeature(TaskRunner& tasks, LayoutAccess& layout, Status& status, Workspace& workspace, BufferAccess& docs, FrameAccess& frame)
        : tasks_(tasks), layout_(layout), status_(status), workspace_(workspace), docs_(docs), frame_(frame) {}
    void toolchains_show();  // "Show the toolchains and PATH"

    void marks(FrameDesc& fd, Font& font);      // (each frame) an Install after each program blit can install
    bool click(const SDL_MouseButtonEvent& b);  // on one of them
    bool key(const SDL_KeyboardEvent& k);       // Enter on such a program's line

private:
    bool install(u64 line);  // the program absent on that line of the tab, if blit can install it

    TaskRunner& tasks_;
    LayoutAccess& layout_;
    Status& status_;
    Workspace& workspace_;
    BufferAccess& docs_;
    FrameAccess& frame_;
    bool asking_ = false;  // (its programs are being asked their versions)
    u64 tab_ = 0;          // the report's tab, as the lines below are of it
    std::vector<std::pair<u64, std::string>> absent_;  // those blit can install: line, program
    u32 button_col_ = 0;   // (one column for all: the lines end alike)
    u32 font_ = ~0u;
    std::vector<u32> cells_;
    std::vector<GridNote> notes_on_[kMaxViews];
};

}  // namespace blit

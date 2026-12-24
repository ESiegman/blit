#pragma once
// "Show sleep, wakes and battery life", "Open a current recording…" and
// "Edit the sleep states and the battery" (apppower.cpp): what a board's
// current says of its sleeps, what woke it, and how long a battery lasts
// (powerlife.hpp), a feature of its own through the parts of AppCore it takes.
#include <map>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class PowerFeature {
public:
    PowerFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, TermAccess& terms, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), terms_(terms), views_(views) {}
    void show();  // the recording in the tab in front, else the last one made
    void open();  // a file chosen
    void edit();  // .blit/power.json, made first where there is none

private:
    // A recording worked on: its file, which current of it, and when its
    // time 0 was, where that is known better than its file says.
    struct Ask {
        std::string path{}, signal{};
        bool placed = false;
        i64 unix_ns = 0;
    };
    void work(Ask ask);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    TermAccess& terms_;
    ViewAccess& views_;
    // The waves made here, each with the recording it is of and that one's
    // time (ns) at the waves' 0.
    std::map<std::string, std::pair<std::string, i64>> made_;
};

}  // namespace blit

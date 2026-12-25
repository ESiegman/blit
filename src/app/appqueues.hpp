#pragma once
// Models of queues (appqueues.cpp): a .queues file's picture in the diagram
// tab beside it (queuemodel.hpp reads, answers and draws it), worked out
// again on a worker as its text is edited, and a measured run set beside it:
// the valid/ready handshakes of waves in a tab, or a trace's spans
// (queuemeasure.hpp). Key in the picture: m, a run beside it.
// A feature of its own, over the diagram tabs (appdiagramview.hpp) and the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "common.hpp"
#include "hdlaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class DiagramViewFeature;
struct Doc;

class QueuesFeature {
public:
    QueuesFeature(DiagramViewFeature& tabs, BufferAccess& docs, PanelHost& panels, Status& status, LayoutAccess& layout, Workspace& workspace, HdlAccess& hdl, PerfAccess& perf, TaskRunner& tasks);
    ~QueuesFeature();
    QueuesFeature(const QueuesFeature&) = delete;
    QueuesFeature& operator=(const QueuesFeature&) = delete;

    void open();     // "Open the queue model": the file in front's, or a new file's
    void measure();  // "Set a measured run beside the queue model…"
    void sync();     // each frame: the pictures whose text was edited, worked out again
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;

private:
    struct Run;
    struct Shown;
    const Doc* text_of(const Doc& picture);
    std::vector<Run> runs();
    void work_out(u64 tab, Shown& s, const Doc& text);

    DiagramViewFeature& tabs_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    LayoutAccess& layout_;
    Workspace& workspace_;
    HdlAccess& hdl_;
    PerfAccess& perf_;
    TaskRunner& tasks_;
    std::map<u64, Shown> shown_;  // by the picture's tab
};

}  // namespace blit

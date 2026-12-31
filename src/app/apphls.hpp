#pragma once
// "Run the HLS C simulation", "Run HLS synthesis" and "Run the HLS C/RTL
// co-simulation" (apphls.cpp), and "Show the HLS schedule", of whichever
// HLS tool ran last: a feature of its own, through the parts of AppCore it
// takes.
#include "bufferaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class HlsFeature {
public:
    HlsFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, LspAccess& code, BufferAccess& docs)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), code_(code), docs_(docs) {}
    void clangd();              // a .clangd for an HLS project, with Vitis's include folder
    void step(int which);  // (HlsStep: 0 C simulation, 1 synthesis, 2 co-simulation)
    void show();
    void schedule();  // (hlsschedule.hpp) opened on the operation of the cursor's line, if it has one
    bool reading() const { return reading_; }

private:
    bool begin(std::function<void()> again);
    void over();
    void show_in(const std::string& in, bool find);
    void go_to_source(const std::string& name, const std::string& in, bool loop);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
    BufferAccess& docs_;
    bool reading_ = false;  // (a project, a report or a schedule, on a worker)
    std::function<void()> next_;  // (what was asked for meanwhile)
};

}  // namespace blit

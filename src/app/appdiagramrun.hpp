#pragma once
// "Run the state machine" and "Check the timing diagram" (appdiagramrun.cpp):
// a Mermaid state diagram (a Markdown fence, a .mmd file, or the state
// machine an HDL design's tab shows) stepped through its events in a
// diagram tab, its unreachable states and missing transitions marked
// (statemachine.hpp); a WaveDrom timing diagram's constraints checked in
// one (timingcheck.hpp). Both follow the text they are from as it is
// edited: a run is taken again, as far as it still goes.
// Keys in a run: 1 to 9 take a step, u (Backspace) takes one back, r
// starts again, e sends events that are typed; the rest are the diagram
// tab's (appdiagramview.hpp).
// A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

struct Doc;

class DiagramRunFeature {
public:
    DiagramRunFeature(BufferAccess& docs, PanelHost& panels, Status& status, HdlAccess& hdl);
    ~DiagramRunFeature();
    DiagramRunFeature(const DiagramRunFeature&) = delete;
    DiagramRunFeature& operator=(const DiagramRunFeature&) = delete;

    void run();    // "Run the state machine"
    void check();  // "Check the timing diagram"
    void sync();   // each frame: the texts that changed, and a new theme
    bool key(const SDL_KeyboardEvent& k);

private:
    struct Going;
    void pick(bool timing);
    void start(Going g);
    void show(Going& g);
    void read(Going& g, bool again);
    Going* of_tab(u64 tab);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    HdlAccess& hdl_;
    std::vector<Going> going_;
};

}  // namespace blit

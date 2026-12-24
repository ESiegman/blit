#pragma once
// "Show the RTOS's tasks and queues" (apprtos.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class RtosFeature {
public:
    RtosFeature(BufferAccess& docs, PanelHost& panels, Status& status, DebugAccess& debug)
        : docs_(docs), panels_(panels), status_(status), debug_(debug) {}
    void show();
    void stopped(bool stopped);  // (a board's session stopped, or ended)
    void tick();  // (once a turn of the loop: read live while it runs and the tab is on show, and what came shown)
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump(bool cursor = false);

private:
    struct RtosUi;
    void layout_then(std::function<void()> then);  // (gdb asked for the kernel's layout, once a session)
    void read();
    void round();
    void where(const std::shared_ptr<struct RtosView>& v);  // (each task not running: where it is, unwound from its saved registers)
    void show(const RtosView& v);
    void fill(i64 at);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    DebugAccess& debug_;
    std::shared_ptr<RtosUi> ui_;
};

}  // namespace blit

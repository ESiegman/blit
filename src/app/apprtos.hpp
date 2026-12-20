#pragma once
// "Show the RTOS's tasks and queues" (apprtos.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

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
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump(bool cursor = false);

private:
    struct RtosUi;
    void read();
    void round();
    void where();  // (each task not running: where it is, unwound from its saved registers)
    void fill(i64 at);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    DebugAccess& debug_;
    std::shared_ptr<RtosUi> ui_;
};

}  // namespace blit

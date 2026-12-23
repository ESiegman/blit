#pragma once
// "Show the streams' health" (appstreamhealth.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "termaccess.hpp"

namespace blit {

class StreamHealthFeature {
public:
    StreamHealthFeature(BufferAccess& docs, PanelHost& panels, Status& status, TermAccess& terms, DebugAccess& debug)
        : docs_(docs), panels_(panels), status_(status), terms_(terms), debug_(debug) {}
    void show();
    void tick();  // (once a turn of the loop: drawn again twice a second at most, while it is on show)
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct Ui;
    void fill(i64 at);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    TermAccess& terms_;
    DebugAccess& debug_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit

#pragma once
// "Look up a pinout…" (apppinouts.cpp, pinouts.hpp): the connectors' and
// boards' cards and every pin on them in one list to search, and the card
// drawn in a tab: a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>

#include "buildaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct PinoutCard;

class PinoutFeature {
public:
    PinoutFeature(InputAccess& input, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build) : input_(input), panels_(panels), status_(status), workspace_(workspace), build_(build) {}
    void pick();
    bool key(const SDL_KeyboardEvent& k);

private:
    void show(const PinoutCard& c, size_t part, size_t pin);
    InputAccess& input_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    u64 tab_ = 0;
};

}  // namespace blit

#pragma once
// "Show the floating-point value here bit by bit" (appfloats.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "floatscope.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class FloatsFeature {
public:
    FloatsFeature(BufferAccess& docs, PanelHost& panels, Status& status) : docs_(docs), panels_(panels), status_(status) {}
    void look();             // at the number at the cursor, or the row chosen in a wave tab
    void look(FloatLook l);  // at what another view has at its cursor (its format none: as its bytes are wide)
    bool key(const SDL_KeyboardEvent& k);

private:
    void look_wave();
    void fill();
    void format_choose();
    void round_choose();
    void other_ask();
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    u64 tab_ = 0;
    FloatLook shown_;
};

}  // namespace blit

#pragma once
// SDL's key events as a terminal's keys (core/keyreport.hpp).
#include <SDL3/SDL_events.h>

#include "keyreport.hpp"

namespace blit {

TermKey term_key(const SDL_KeyboardEvent& k);

}  // namespace blit

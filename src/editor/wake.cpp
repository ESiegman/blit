// The main loop woken from another thread (src/editor/wake.hpp).
#include <SDL3/SDL.h>

#include "wake.hpp"

#include <SDL3/SDL_events.h>

namespace blit {

static_assert(sizeof(Wake) == sizeof(Sint32));

void post_wake(Wake w) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_USER;
    ev.user.code = static_cast<Sint32>(w);
    SDL_PushEvent(&ev);
}

}  // namespace blit

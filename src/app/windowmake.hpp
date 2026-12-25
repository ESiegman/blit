// A window of the desktop's, made.
#pragma once

struct SDL_Window;

namespace blit {

// A window blit draws in with the GPU, on show; null when SDL cannot make
// one (SDL_GetError says why).
SDL_Window* window_make(const char* title, int w, int h);

}  // namespace blit

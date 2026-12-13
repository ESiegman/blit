#pragma once
// The keyboard's modifiers as blit uses them on each platform.
#include <SDL3/SDL_keycode.h>

namespace blit {

// The platform's shortcut modifier (Cmd on macOS, Ctrl elsewhere) and the
// modifier that moves by words (Option on macOS, Ctrl elsewhere).
#if defined(__APPLE__)
inline constexpr SDL_Keymod kPrimaryMod = SDL_KMOD_GUI;
inline constexpr SDL_Keymod kWordMod = SDL_KMOD_ALT;
#else
inline constexpr SDL_Keymod kPrimaryMod = SDL_KMOD_CTRL;
inline constexpr SDL_Keymod kWordMod = SDL_KMOD_CTRL;
#endif
// Ctrl is both the editor's key and Vim's (everywhere but on a Mac). With
// modes on, Vim keeps its Ctrl keys while the text has the keyboard, and
// the editor's commands it takes them from are on Ctrl+Shift or Alt as well
// (docs/commands.md, "Keys without Cmd"; vim_owns_key() in appvim.cpp).
inline constexpr bool kCtrlShared = kPrimaryMod == SDL_KMOD_CTRL;

}  // namespace blit

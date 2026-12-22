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

// Where it is both, the Ctrl+Alt chords that stay the editor's with the
// keyboard in a terminal; the others there are the program's (Esc, then
// Ctrl's character).
constexpr bool editors_in_terminal(SDL_Keycode key, bool ctrl, bool alt, bool shift) {
    if (!ctrl || !alt) return false;
    if (shift) return true;  // (the splits' sizes, tabs moved to them, the layout change made again)
    switch (key) {
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_UP:
        case SDLK_DOWN:  // (the splits)
        case SDLK_Z:
        case SDLK_RETURN:
        case SDLK_BACKSLASH:  // (the layout change undone, the split maximized, its size locked: Ctrl+\ alone is copy mode's still)
        case SDLK_GRAVE:  // (the drawer)
        case SDLK_Y:  // (the debug console, from a terminal beside it: readline's Ctrl+Alt+Y is Esc then Ctrl+Y still)
            return true;
        default: return false;
    }
}

}  // namespace blit

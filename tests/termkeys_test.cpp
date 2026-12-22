// Which Ctrl+Alt chords are the editor's with the keyboard in a terminal,
// where Ctrl is the editor's key and the program's (keymods.hpp): the rule
// itself, so that a Mac's run checks it too.
#include <cstdio>
#include <initializer_list>

#include "keymods.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, bool got, bool want) {
    if (got == want) return;
    std::printf("FAIL: %s: %s\n", what, got ? "the editor's" : "the program's");
    ++failed;
}

int main() {
    for (const SDL_Keycode k : {SDLK_Z, SDLK_RETURN, SDLK_BACKSLASH, SDLK_LEFT, SDLK_RIGHT, SDLK_UP, SDLK_DOWN, SDLK_Y, SDLK_GRAVE}) {
        check("Ctrl+Alt with one of the editor's", editors_in_terminal(k, true, true, false), true);
        check("with Ctrl alone", editors_in_terminal(k, true, false, false), false);
        check("with Alt alone", editors_in_terminal(k, false, true, false), false);
        check("by itself", editors_in_terminal(k, false, false, false), false);
        check("Ctrl+Shift (copying and the rest are asked elsewhere)", editors_in_terminal(k, true, false, true), false);
    }
    for (const SDL_Keycode k : {SDLK_A, SDLK_C, SDLK_E, SDLK_H, SDLK_X, SDLK_BACKSPACE, SDLK_SPACE}) {
        check("Ctrl+Alt with any other", editors_in_terminal(k, true, true, false), false);
        check("with Shift too", editors_in_terminal(k, true, true, true), true);
    }
    if (failed) std::printf("termkeys: %d failed\n", failed);
    else std::printf("termkeys: all passed\n");
    return failed != 0;
}

// Keys as a terminal's program is told of them (keyreport.hpp, termkey.hpp):
// xterm's bytes, each of the keyboard protocol's levels, and SDL's events as
// a terminal's keys.
#include <cstdio>
#include <string>

#include "keyreport.hpp"
#include "term.hpp"
#include "termkey.hpp"

using namespace blit;
using K = TermKey;

static int failed = 0;

static std::string shown(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '\x1b') out += "^[";
        else if (static_cast<unsigned char>(c) < 0x20) out += "^" + std::string(1, static_cast<char>(c + '@'));
        else if (c == 0x7F) out += "^?";
        else out += c;
    }
    return out;
}

static void check(const char* what, const std::string& got, const std::string& want) {
    if (shown(got) == want) return;
    std::printf("FAIL: %s: %s, not %s\n", what, shown(got).c_str(), want.c_str());
    ++failed;
}
static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failed;
}

static K key(u32 code, u32 mods = 0, K::Event event = K::kPress) {
    K k;
    k.code = code, k.mods = mods, k.event = event;
    if (code >= 'a' && code <= 'z') k.shifted = code - 32;
    k.types = code < K::kEscape && !(mods & (K::kCtrl | K::kAlt | K::kSuper));
    return k;
}
static K typed(u32 code, const char* text, u32 mods = 0, K::Event event = K::kPress) {
    K k = key(code, mods, event);
    k.text = text, k.types = true;
    return k;
}
static std::string say(const K& k, u32 flags) {
    KeyModes m;
    m.flags = flags;
    return key_report(k, m);
}

static SDL_KeyboardEvent sdl(SDL_Keycode key, Uint16 mod = 0, SDL_Scancode at = SDL_SCANCODE_UNKNOWN, SDL_EventType type = SDL_EVENT_KEY_DOWN) {
    SDL_KeyboardEvent e{};
    e.type = type, e.key = key, e.mod = mod, e.scancode = at, e.down = type == SDL_EVENT_KEY_DOWN;
    return e;
}

int main() {
    // xterm's, asked for nothing.
    check("a letter", say(typed('a', "a"), 0), "a");
    check("a letter whose text has not come", say(key('a'), 0), "");
    check("Ctrl+I", say(key('i', K::kCtrl), 0), "^I");
    check("Tab", say(key(K::kTab), 0), "^I");
    check("Shift+Tab", say(key(K::kTab, K::kShift), 0), "^[[Z");
    check("Ctrl+Alt+A", say(key('a', K::kCtrl | K::kAlt), 0), "^[^A");
    check("Alt+Shift+A", say(key('a', K::kAlt | K::kShift), 0), "^[A");
    check("Up", say(key(K::kUp), 0), "^[[A");
    check("Ctrl+Up", say(key(K::kUp, K::kCtrl), 0), "^[[1;5A");
    check("Num Lock has no old form", say(key(K::kUp, K::kNum), 0), "^[[A");
    check("F1", say(key(K::kF1), 0), "^[OP");
    check("F3", say(key(K::kF1 + 2), 0), "^[OR");
    check("Shift+F3", say(key(K::kF1 + 2, K::kShift), 0), "^[[1;2R");
    check("F4", say(key(K::kF1 + 3), 0), "^[OS");
    check("F5", say(key(K::kF1 + 4), 0), "^[[15~");
    check("F12", say(key(K::kF1 + 11, K::kShift), 0), "^[[24;2~");
    check("the keypad's Up", say(key(K::kKpUp), 0), "^[[A");
    check("a Shift", say(key(K::kLeftShift, K::kShift), 0), "");
    check("a release", say(key(K::kUp, 0, K::kRelease), 0), "");
    {
        KeyModes m;
        m.app_cursor = true;
        check("application cursor keys", key_report(key(K::kUp), m), "^[OA");
        check("which modifiers end", key_report(key(K::kUp, K::kShift), m), "^[[1;2A");
        m.enter = "\r\n";
        check("a port's Return", key_report(key(K::kEnter), m), "^M^J");
        m.other_keys = 2;
        check("modifyOtherKeys", key_report(key('i', K::kCtrl), m), "^[[27;5;105~");
        check("its Shift+Return", key_report(key(K::kEnter, K::kShift), m), "^[[27;2;13~");
        m.flags = kKeysApart;
        check("told apart, the arrows are CSI's", key_report(key(K::kUp), m), "^[[A");
        m.alt_escapes = false, m.other_keys = 0, m.flags = 0;
        check("Option on a Mac", key_report(key('a', K::kAlt), m), "");
    }

    // 1: told apart.
    check("1: Ctrl+I", say(key('i', K::kCtrl), 1), "^[[105;5u");
    check("1: Tab", say(key(K::kTab), 1), "^I");
    check("1: Shift+Tab", say(key(K::kTab, K::kShift), 1), "^[[9;2u");
    check("1: Esc", say(key(K::kEscape), 1), "^[[27u");
    check("1: Return", say(key(K::kEnter, K::kNum), 1), "^M");
    check("1: Shift+Return", say(key(K::kEnter, K::kShift), 1), "^[[13;2u");
    check("1: a letter", say(typed('a', "A", K::kShift), 1), "A");
    check("1: Ctrl+Shift+I is the unshifted key", say(key('i', K::kCtrl | K::kShift), 1), "^[[105;6u");
    check("1: Caps Lock is not told with a letter", say(key('i', K::kCtrl | K::kCaps), 1), "^[[105;5u");
    check("1: but with a key that types nothing", say(key(K::kUp, K::kNum), 1), "^[[1;129A");
    check("1: F1", say(key(K::kF1), 1), "^[[P");
    check("1: F3 is not a cursor's place", say(key(K::kF1 + 2, K::kShift), 1), "^[[13;2~");
    check("1: F13", say(key(K::kF1 + 12), 1), "^[[57376u");
    check("1: the keypad's Enter", say(key(K::kKpEnter), 1), "^[[57414u");
    check("1: the keypad's 1 types", say(typed(K::kKp0 + 1, "1", K::kNum), 1), "1");
    check("1: Super", say(key('k', K::kSuper), 1), "^[[107;9u");
    check("1: a Ctrl by itself", say(key(K::kLeftCtrl, K::kCtrl), 1), "");
    check("1: an arrow held", say(key(K::kUp, 0, K::kRepeat), 1), "^[[A");

    // 2: events.
    check("3: an arrow held", say(key(K::kUp, 0, K::kRepeat), 3), "^[[1;1:2A");
    check("3: and let go of", say(key(K::kUp, 0, K::kRelease), 3), "^[[1;1:3A");
    check("3: Ctrl+A let go of", say(key('a', K::kCtrl, K::kRelease), 3), "^[[97;5:3u");
    check("3: a letter held types", say(typed('a', "a", 0, K::kRepeat), 3), "a");
    check("3: Return held", say(key(K::kEnter, 0, K::kRepeat), 3), "^M");
    check("3: Return let go of", say(key(K::kEnter, 0, K::kRelease), 3), "");
    check("2: a press alone is as it was", say(key('a', K::kCtrl), 2), "^A");
    check("2: its repeat is not", say(key('a', K::kCtrl, K::kRepeat), 2), "^[[97;5:2u");
    KeyModes m;
    m.flags = 3;
    check("3: which releases are told", key_release_due(key(K::kUp), m) && key_release_due(key('a', K::kCtrl), m) && !key_release_due(key(K::kEnter), m) && !key_release_due(key('a'), m));
    m.flags = 11;
    check("11: all of them", key_release_due(key(K::kEnter), m) && key_release_due(key('a'), m) && key_release_due(key(K::kLeftShift), m));
    m.flags = 9;
    check("9: none", !key_release_due(key('a'), m));

    // 4: alternates.
    check("5: with Shift", say(key('a', K::kCtrl | K::kShift), 5), "^[[97:65;6u");
    check("5: without", say(key('a', K::kCtrl), 5), "^[[97;5u");
    {
        K k = key('c', K::kCtrl);  // (a Russian layout's Ctrl+С, U+0441)
        k.native = 0x441, k.shifted = 0x421, k.base = 'c';
        check("1: another layout's, as the US key", say(k, 1), "^[[99;5u");
        check("5: its own, and the US key", say(k, 5), "^[[1089::99;5u");
        k.mods |= K::kShift;
        check("5: and with Shift", say(k, 5), "^[[1089:1057:99;6u");
    }

    // 8 and 16: every key, and its text.
    check("8: a letter", say(typed('a', "a"), 8), "^[[97u");
    check("8: Return", say(key(K::kEnter), 8), "^[[13u");
    check("8: Caps Lock told", say(typed('a', "A", K::kCaps), 8), "^[[97;65u");
    check("8: a Shift", say(key(K::kLeftShift, K::kShift), 8), "^[[57441;2u");
    check("10: Return let go of", say(key(K::kEnter, 0, K::kRelease), 10), "^[[13;1:3u");
    check("24: a letter's text", say(typed('a', "A", K::kShift), 24), "^[[97;2;65u");
    check("24: with no modifiers", say(typed('a', "a"), 24), "^[[97;;97u");
    check("26: held", say(typed('a', "a", 0, K::kRepeat), 26), "^[[97;1:2;97u");
    check("26: let go of, no text", say(typed('a', "a", 0, K::kRelease), 26), "^[[97;1:3u");
    check("24: an input method's text", say(typed(0, "\xe6\x97\xa5\xe6\x9c\xac"), 24), "^[[0;;26085:26412u");
    check("8: which is sent as it is where text is not asked for", say(typed(0, "\xc3\xa9"), 8), "\xc3\xa9");
    check("31: all of it", say(typed('a', "A", K::kShift), 31), "^[[97:65;2;65u");

    // 32: serials.
    m.flags = 33, m.serial = 4711;
    check("33: Ctrl+A", key_report(key('a', K::kCtrl), m), "^[[97;5;;4711u");
    check("33: Up", key_report(key(K::kUp), m), "^[[1;1;;4711A");
    check("33: Shift+Page Up", key_report(key(K::kPageUp, K::kShift), m), "^[[5;2;;4711~");
    m.flags = 56;
    check("56: a letter with its text", key_report(typed('a', "a"), m), "^[[97;1;97;4711u");

    // The flags a program asks for: a stack for each screen; forgotten at a
    // command's end (a shell's mark), but not at one that came through tmux.
    {
        Term t(20, 4);
        t.feed("\x1b[>1u\x1b[>255u\x1b[?u");
        check("those done are answered", t.take_reply(), "^[[?63u");
        t.feed("\x1b[<u\x1b[=4;2u\x1b[?u\x1b[=1;3u\x1b[?u");
        check("popped, set, taken away", t.take_reply(), "^[[?5u^[[?4u");
        t.feed("\x1b[?1049h\x1b[?u\x1b[>3u\x1b[?1049l\x1b[?u");
        check("each screen's own", t.take_reply(), "^[[?0u^[[?4u");
        t.feed("\x1b[>4;2m\x1b[?1h\x1b[?1049h\x1bPtmux;\x1b\x1b]133;D;0\x07\x1b\\");
        check("tmux's keys are not its shell's to end", t.kitty_keys() == 3 && t.modify_other_keys() == 2 && t.app_cursor_keys());
        t.feed("\x1b]133;D;137\x07");
        check("a crash", t.kitty_keys() == 0 && t.modify_other_keys() == 0 && !t.app_cursor_keys());
        t.feed("\x1b[?1049l");
        check("on both screens", t.kitty_keys() == 0);
    }

    // SDL's events.
    {
        K k = term_key(sdl(SDLK_I, SDL_KMOD_LCTRL));
        check("Ctrl+I from SDL", k.code == 'i' && k.mods == K::kCtrl && !k.types && k.shifted == 'I');
        check("a letter types", term_key(sdl(SDLK_I, SDL_KMOD_LSHIFT)).types);
        check("an arrow does not", !term_key(sdl(SDLK_UP)).types && term_key(sdl(SDLK_UP)).code == K::kUp);
        check("F13", term_key(sdl(SDLK_F13)).code == K::kF1 + 12);
        check("the keypad with Num Lock", term_key(sdl(SDLK_KP_7, SDL_KMOD_NUM)).code == K::kKp0 + 7 && term_key(sdl(SDLK_KP_7, SDL_KMOD_NUM)).types);
#if !defined(__APPLE__)
        check("and without", term_key(sdl(SDLK_KP_7)).code == K::kKpHome && !term_key(sdl(SDLK_KP_7)).types && term_key(sdl(SDLK_KP_0)).code == K::kKpInsert &&
                                 term_key(sdl(SDLK_KP_PERIOD)).code == K::kKpDelete);
        check("Alt is Meta", !term_key(sdl(SDLK_A, SDL_KMOD_LALT)).types);
#endif
        check("a Ctrl pressed has Ctrl", term_key(sdl(SDLK_LCTRL)).mods == K::kCtrl);
        k = term_key(sdl(SDLK_LCTRL, SDL_KMOD_LCTRL, SDL_SCANCODE_UNKNOWN, SDL_EVENT_KEY_UP));
        check("let go of, it has not", k.mods == 0 && k.event == K::kRelease);
        check("unless the other is held", term_key(sdl(SDLK_LCTRL, SDL_KMOD_LCTRL | SDL_KMOD_RCTRL, SDL_SCANCODE_UNKNOWN, SDL_EVENT_KEY_UP)).mods == K::kCtrl);
        check("its place on a US keyboard", term_key(sdl(SDLK_A, SDL_KMOD_LCTRL, SDL_SCANCODE_Q)).base == 'q');
        check("the same key as it is let go of", term_key(sdl(SDLK_A, 0, SDL_SCANCODE_Q)).id == term_key(sdl(SDLK_A, SDL_KMOD_LSHIFT, SDL_SCANCODE_Q, SDL_EVENT_KEY_UP)).id);
    }
    if (failed) std::printf("keyreport: %d failed\n", failed);
    else std::printf("keyreport: all passed\n");
    return failed != 0;
}

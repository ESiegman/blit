#include "termkey.hpp"

#include <iterator>
#include <utility>

namespace blit {

namespace {

#if defined(__APPLE__)
constexpr bool kMacKeys = true;
#else
constexpr bool kMacKeys = false;
#endif

using K = TermKey;

u32 special(SDL_Keycode key) {
    if (key >= SDLK_F1 && key <= SDLK_F12) return K::kF1 + (key - SDLK_F1);
    if (key >= SDLK_F13 && key <= SDLK_F24) return K::kF1 + 12 + (key - SDLK_F13);
    if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return K::kKp0 + 1 + (key - SDLK_KP_1);
    switch (key) {
        case SDLK_ESCAPE: return K::kEscape;
        case SDLK_RETURN: return K::kEnter;
        case SDLK_TAB: return K::kTab;
        case SDLK_BACKSPACE: return K::kBackspace;
        case SDLK_INSERT: return K::kInsert;
        case SDLK_DELETE: return K::kDelete;
        case SDLK_LEFT: return K::kLeft;
        case SDLK_RIGHT: return K::kRight;
        case SDLK_UP: return K::kUp;
        case SDLK_DOWN: return K::kDown;
        case SDLK_PAGEUP: return K::kPageUp;
        case SDLK_PAGEDOWN: return K::kPageDown;
        case SDLK_HOME: return K::kHome;
        case SDLK_END: return K::kEnd;
        case SDLK_CAPSLOCK: return K::kCapsLock;
        case SDLK_SCROLLLOCK: return K::kScrollLock;
        case SDLK_NUMLOCKCLEAR: return K::kNumLock;
        case SDLK_PRINTSCREEN: return K::kPrintScreen;
        case SDLK_PAUSE: return K::kPause;
        case SDLK_APPLICATION:
        case SDLK_MENU: return K::kMenu;
        case SDLK_KP_0: return K::kKp0;
        case SDLK_KP_PERIOD: return K::kKpDecimal;
        case SDLK_KP_DIVIDE: return K::kKpDivide;
        case SDLK_KP_MULTIPLY: return K::kKpMultiply;
        case SDLK_KP_MINUS: return K::kKpSubtract;
        case SDLK_KP_PLUS: return K::kKpAdd;
        case SDLK_KP_ENTER: return K::kKpEnter;
        case SDLK_KP_EQUALS: return K::kKpEqual;
        case SDLK_KP_COMMA: return K::kKpSeparator;
        case SDLK_MEDIA_PLAY: return K::kMediaPlay;
        case SDLK_MEDIA_PAUSE: return K::kMediaPause;
        case SDLK_MEDIA_PLAY_PAUSE: return K::kMediaPlayPause;
        case SDLK_MEDIA_STOP: return K::kMediaStop;
        case SDLK_MEDIA_FAST_FORWARD: return K::kMediaForward;
        case SDLK_MEDIA_REWIND: return K::kMediaRewind;
        case SDLK_MEDIA_NEXT_TRACK: return K::kMediaNext;
        case SDLK_MEDIA_PREVIOUS_TRACK: return K::kMediaPrevious;
        case SDLK_MEDIA_RECORD: return K::kMediaRecord;
        case SDLK_VOLUMEDOWN: return K::kVolumeDown;
        case SDLK_VOLUMEUP: return K::kVolumeUp;
        case SDLK_MUTE: return K::kMute;
        case SDLK_LSHIFT: return K::kLeftShift;
        case SDLK_LCTRL: return K::kLeftCtrl;
        case SDLK_LALT: return K::kLeftAlt;
        case SDLK_LGUI: return K::kLeftSuper;
        case SDLK_LHYPER: return K::kLeftHyper;
        case SDLK_LMETA: return K::kLeftMeta;
        case SDLK_RSHIFT: return K::kRightShift;
        case SDLK_RCTRL: return K::kRightCtrl;
        case SDLK_RALT: return K::kRightAlt;
        case SDLK_RGUI: return K::kRightSuper;
        case SDLK_RHYPER: return K::kRightHyper;
        case SDLK_RMETA: return K::kRightMeta;
        case SDLK_MODE: return K::kLevel3Shift;
        case SDLK_LEVEL5_SHIFT: return K::kLevel5Shift;
        default: return 0;
    }
}

// The keypad's digits with Num Lock off.
u32 unlocked(u32 code) {
    static constexpr u32 kDigits[] = {K::kKpInsert, K::kKpEnd, K::kKpDown, K::kKpPageDown, K::kKpLeft, K::kKpBegin, K::kKpRight, K::kKpHome, K::kKpUp, K::kKpPageUp};
    if (code == K::kKpDecimal) return K::kKpDelete;
    return code >= K::kKp0 && code < K::kKp0 + std::size(kDigits) ? kDigits[code - K::kKp0] : code;
}

bool character(SDL_Keycode key) { return key >= 0x20 && key != 0x7F && !(key & (SDLK_SCANCODE_MASK | SDLK_EXTENDED_MASK)); }

// What a place on the keyboard types on a US one.
u32 us_key(SDL_Scancode s) {
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return 'a' + static_cast<u32>(s - SDL_SCANCODE_A);
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return '1' + static_cast<u32>(s - SDL_SCANCODE_1);
    static constexpr std::pair<SDL_Scancode, char> kRest[] = {
        {SDL_SCANCODE_0, '0'}, {SDL_SCANCODE_SPACE, ' '}, {SDL_SCANCODE_MINUS, '-'}, {SDL_SCANCODE_EQUALS, '='}, {SDL_SCANCODE_LEFTBRACKET, '['},
        {SDL_SCANCODE_RIGHTBRACKET, ']'}, {SDL_SCANCODE_BACKSLASH, '\\'}, {SDL_SCANCODE_SEMICOLON, ';'}, {SDL_SCANCODE_APOSTROPHE, '\''},
        {SDL_SCANCODE_GRAVE, '`'}, {SDL_SCANCODE_COMMA, ','}, {SDL_SCANCODE_PERIOD, '.'}, {SDL_SCANCODE_SLASH, '/'}};
    for (const auto& [at, c] : kRest)
        if (at == s) return static_cast<u32>(c);
    return 0;
}

// A modifier's own bit, which its own press has and its letting go has not
// (unless the other side's is still held).
u32 own_mod(u32 code) {
    switch (code) {
        case K::kLeftShift:
        case K::kRightShift: return K::kShift;
        case K::kLeftCtrl:
        case K::kRightCtrl: return K::kCtrl;
        case K::kLeftAlt:
        case K::kRightAlt: return K::kAlt;
        case K::kLeftSuper:
        case K::kRightSuper: return K::kSuper;
        case K::kLeftHyper:
        case K::kRightHyper: return K::kHyper;
        case K::kLeftMeta:
        case K::kRightMeta: return K::kMeta;
        default: return 0;
    }
}

SDL_Keymod own_side(SDL_Keycode key) {
    switch (key) {
        case SDLK_LSHIFT: return SDL_KMOD_LSHIFT;
        case SDLK_RSHIFT: return SDL_KMOD_RSHIFT;
        case SDLK_LCTRL: return SDL_KMOD_LCTRL;
        case SDLK_RCTRL: return SDL_KMOD_RCTRL;
        case SDLK_LALT: return SDL_KMOD_LALT;
        case SDLK_RALT: return SDL_KMOD_RALT;
        case SDLK_LGUI: return SDL_KMOD_LGUI;
        case SDLK_RGUI: return SDL_KMOD_RGUI;
        default: return SDL_KMOD_NONE;
    }
}

}  // namespace

TermKey term_key(const SDL_KeyboardEvent& k) {
    TermKey out;
    out.event = k.type == SDL_EVENT_KEY_UP ? K::kRelease : k.repeat ? K::kRepeat : K::kPress;
    out.id = k.scancode != SDL_SCANCODE_UNKNOWN ? static_cast<u32>(k.scancode) : k.key | 1u << 31;
    out.code = special(k.key);
    const SDL_Keymod held = out.event == K::kRelease ? static_cast<SDL_Keymod>(k.mod & ~own_side(k.key)) : k.mod;
    if (held & SDL_KMOD_SHIFT) out.mods |= K::kShift;
    if (held & SDL_KMOD_ALT) out.mods |= K::kAlt;
    if (held & SDL_KMOD_CTRL) out.mods |= K::kCtrl;
    if (held & SDL_KMOD_GUI) out.mods |= K::kSuper;
    if (held & SDL_KMOD_CAPS) out.mods |= K::kCaps;
    if (!kMacKeys && (held & SDL_KMOD_NUM)) out.mods |= K::kNum;  // (a Mac has no Num Lock: its keypad always types)
    if (out.event != K::kRelease) out.mods |= own_mod(out.code);
    if (!kMacKeys && !(out.mods & K::kNum)) out.code = unlocked(out.code);
    if (!out.code && character(k.key)) {
        out.code = k.key;
        if (k.scancode != SDL_SCANCODE_UNKNOWN) {
            const SDL_Keycode own = SDL_GetKeyFromScancode(k.scancode, SDL_KMOD_NONE, false), shifted = SDL_GetKeyFromScancode(k.scancode, SDL_KMOD_SHIFT, false);
            if (character(own) && own != out.code) out.native = own;
            if (character(shifted)) out.shifted = shifted;
            out.base = us_key(k.scancode);
        }
        if (!out.shifted && out.code >= 'a' && out.code <= 'z') out.shifted = out.code - 'a' + 'A';
    }
    const bool pad = out.code >= K::kKp0 && out.code <= K::kKpSeparator && out.code != K::kKpEnter;
    const bool chars = out.code && !special(k.key);
    // (Option types letters of its own on a Mac; elsewhere Alt is Meta.)
    out.types = (chars || pad) && !(out.mods & (K::kCtrl | K::kSuper | (kMacKeys ? 0u : static_cast<u32>(K::kAlt))));
    return out;
}

}  // namespace blit

#pragma once
// A key as a terminal's program is told of it: the bytes xterm's keys have
// always been, and the forms a program asks for so that no two keys look
// the same (the kitty keyboard protocol's flags, xterm's modifyOtherKeys).
// Knows no window and no toolkit: termkey.hpp makes a TermKey of SDL's.
#include <string>

#include "common.hpp"

namespace blit {

// The keyboard protocol's flags (CSI > flags u), each asked for by itself.
enum : u32 {
    kKeysApart = 1,        // keys told apart: Esc, Ctrl and Alt with a key, the keypad's
    kKeysEvents = 2,       // a key held (repeats) and let go of told too
    kKeysAlternates = 4,   // with each key, what it is with Shift, and on a US keyboard
    kKeysAll = 8,          // every key an escape code, those that type and the modifiers too
    kKeysText = 16,        // (with kKeysAll) and the text it types
    kKeysSerials = 32,     // each told with a number of its own
    kKeysFlags = 63,       // those done
};

struct TermKey {
    // Keys with no character: the protocol's own numbers for them.
    enum : u32 {
        kEscape = 57344, kEnter, kTab, kBackspace, kInsert, kDelete, kLeft, kRight, kUp, kDown, kPageUp, kPageDown, kHome, kEnd,
        kCapsLock, kScrollLock, kNumLock, kPrintScreen, kPause, kMenu,
        kF1,  // (to F35)
        kKp0 = 57399,  // (to 9)
        kKpDecimal = 57409, kKpDivide, kKpMultiply, kKpSubtract, kKpAdd, kKpEnter, kKpEqual, kKpSeparator,
        kKpLeft, kKpRight, kKpUp, kKpDown, kKpPageUp, kKpPageDown, kKpHome, kKpEnd, kKpInsert, kKpDelete, kKpBegin,
        kMediaPlay, kMediaPause, kMediaPlayPause, kMediaReverse, kMediaStop, kMediaForward, kMediaRewind, kMediaNext, kMediaPrevious, kMediaRecord,
        kVolumeDown, kVolumeUp, kMute,
        kLeftShift, kLeftCtrl, kLeftAlt, kLeftSuper, kLeftHyper, kLeftMeta, kRightShift, kRightCtrl, kRightAlt, kRightSuper, kRightHyper, kRightMeta,
        kLevel3Shift, kLevel5Shift,
    };
    enum Mod : u32 { kShift = 1, kAlt = 2, kCtrl = 4, kSuper = 8, kHyper = 16, kMeta = 32, kCaps = 64, kNum = 128, kLocks = kCaps | kNum };
    enum Event : u8 { kPress = 1, kRepeat = 2, kRelease = 3 };

    u32 code = 0;     // its character without Shift, or one of the numbers above (0: text that came with no key)
    u32 native = 0;   // that character on the keyboard's own layout, where `code` is the US one of a layout with no Latin letters (0: the same)
    u32 shifted = 0;  // its character with Shift, and the one in its place on a US keyboard (0: not known)
    u32 base = 0;
    u32 mods = 0;
    Event event = kPress;
    bool types = false;  // it types text (which comes after it, and may be none yet)
    std::string text;    // what it typed
    u32 id = 0;          // which key it is: the same as it is pressed and let go of
};

// What the program asked for.
struct KeyModes {
    u32 flags = 0;       // kKeys*
    u32 other_keys = 0;  // xterm's modifyOtherKeys
    bool app_cursor = false;
    bool alt_escapes = true;  // Alt and a key: ESC before it (not on a Mac, where Option types)
    const char* enter = "\r";  // (a serial port's own)
    u32 serial = 0;      // this event's number (kKeysSerials)
};

bool key_is_modifier(u32 code);  // Shift, Ctrl and the like, and the locks
// The bytes a key is told with; "" for none (a key the program is not told
// of; one that types, whose text has not come). A key let go of is to be
// asked about only if key_release_due() said so as it was pressed.
std::string key_report(const TermKey& k, const KeyModes& m);
bool key_release_due(const TermKey& k, const KeyModes& m);

}  // namespace blit

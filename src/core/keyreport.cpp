#include "keyreport.hpp"

#include <array>

#include "utf8.hpp"

namespace blit {

namespace {

using K = TermKey;

// The keys told as a letter or a number and "~", in both the old form and the protocol's.
struct Form {
    u32 number;
    char end;
};
Form form_of(u32 code) {
    static constexpr std::array<u8, 12> kTildes = {0, 0, 13, 0, 15, 17, 18, 19, 20, 21, 23, 24};
    if (code >= K::kF1 && code < K::kF1 + 12) {
        const u32 n = code - K::kF1;
        return kTildes[n] ? Form{kTildes[n], '~'} : Form{1, static_cast<char>('P' + n)};  // (F3 is 13 ~: CSI R is where the cursor is)
    }
    switch (code) {
        case K::kEscape: return {27, 'u'};
        case K::kEnter: return {13, 'u'};
        case K::kTab: return {9, 'u'};
        case K::kBackspace: return {127, 'u'};
        case K::kInsert: return {2, '~'};
        case K::kDelete: return {3, '~'};
        case K::kPageUp: return {5, '~'};
        case K::kPageDown: return {6, '~'};
        case K::kUp: return {1, 'A'};
        case K::kDown: return {1, 'B'};
        case K::kRight: return {1, 'C'};
        case K::kLeft: return {1, 'D'};
        case K::kKpBegin: return {1, 'E'};
        case K::kEnd: return {1, 'F'};
        case K::kHome: return {1, 'H'};
        default: return {code, 'u'};
    }
}

// The keypad's keys as the others that do the same, for a program that has not asked which it was.
u32 off_keypad(u32 code) {
    switch (code) {
        case K::kKpEnter: return K::kEnter;
        case K::kKpLeft: return K::kLeft;
        case K::kKpRight: return K::kRight;
        case K::kKpUp: return K::kUp;
        case K::kKpDown: return K::kDown;
        case K::kKpPageUp: return K::kPageUp;
        case K::kKpPageDown: return K::kPageDown;
        case K::kKpHome: return K::kHome;
        case K::kKpEnd: return K::kEnd;
        case K::kKpInsert: return K::kInsert;
        case K::kKpDelete: return K::kDelete;
        default: return code;
    }
}

bool enter_tab_backspace(u32 code) { return code == K::kEnter || code == K::kTab || code == K::kBackspace; }
bool character(u32 code) { return code && (code < K::kEscape || code > K::kLevel5Shift); }

// xterm's keys, and with modifyOtherKeys 2 those it tells apart (CSI 27;mods;code ~).
std::string old_report(const TermKey& k, const KeyModes& m) {
    const u32 code = off_keypad(k.code);
    const u32 mods = k.mods & (K::kShift | K::kAlt | K::kCtrl);
    const bool shift = mods & K::kShift, alt = mods & K::kAlt, ctrl = mods & K::kCtrl, others = m.other_keys == 2;
    auto other = [&](u32 c) { return "\x1b[27;" + std::to_string(1 + mods) + ";" + std::to_string(c) + "~"; };
    switch (code) {
        case K::kEnter:
            if (others && (shift || ctrl)) return other(13);
            return alt ? "\x1b\r" : m.enter;
        case K::kBackspace: return ctrl ? "\x08" : alt ? "\x1b\x7f" : "\x7f";
        case K::kTab: return shift ? "\x1b[Z" : "\t";
        case K::kEscape: return "\x1b";
        default: break;
    }
    if (character(code)) {
        if (k.mods & K::kSuper) return {};
        if ((ctrl || (alt && m.alt_escapes)) && others && code < 0x7F) return other(code);
        if (ctrl) {  // the control characters
            std::string s;
            if (code >= 'a' && code <= 'z') s = static_cast<char>(code - 'a' + 1);
            else if (code == ' ' || code == '2') s = std::string(1, '\0');
            else if (code == '[' || code == '3') s = "\x1b";
            else if (code == '\\' || code == '4') s = "\x1c";
            else if (code == ']' || code == '5') s = "\x1d";
            else if (code == '6') s = "\x1e";
            else if (code == '/' || code == '-' || code == '7') s = "\x1f";
            return !s.empty() && alt ? "\x1b" + s : s;
        }
        if (alt && m.alt_escapes && code >= 'a' && code <= 'z') return std::string("\x1b") + static_cast<char>(shift ? code - 'a' + 'A' : code);
        return {};
    }
    const Form f = form_of(code);
    if (f.end == 'u') return {};  // (a key xterm has none for)
    if (code == K::kF1 + 2) return mods ? "\x1b[1;" + std::to_string(1 + mods) + "R" : "\x1bOR";
    if (f.end == '~') return "\x1b[" + std::to_string(f.number) + (mods ? ";" + std::to_string(1 + mods) : "") + "~";
    if (mods) return "\x1b[1;" + std::to_string(1 + mods) + f.end;
    return std::string(m.app_cursor || f.end >= 'P' ? "\x1bO" : "\x1b[") + f.end;
}

}  // namespace

bool key_is_modifier(u32 code) { return (code >= K::kLeftShift && code <= K::kLevel5Shift) || code == K::kCapsLock || code == K::kNumLock || code == K::kScrollLock; }

bool key_release_due(const TermKey& k, const KeyModes& m) {
    if (!(m.flags & kKeysEvents) || !k.code) return false;
    if (m.flags & kKeysAll) return true;
    return !k.types && !key_is_modifier(k.code) && !enter_tab_backspace(k.code);  // (Enter, Tab, Backspace: so that "reset" can be typed after a crash)
}

std::string key_report(const TermKey& k, const KeyModes& m) {
    const bool all = m.flags & kKeysAll;
    if (!k.code && !(all && (m.flags & kKeysText))) return k.text;  // (an input method's text)
    const bool release = k.event == K::kRelease;
    if (release && !(m.flags & kKeysEvents)) return {};
    if (!all) {
        if (k.types && !release) return k.text;
        if (key_is_modifier(k.code)) return {};
        const bool other_event = (m.flags & kKeysEvents) && k.event != K::kPress;
        if (!(m.flags & kKeysApart) && !other_event) return old_report(k, m);
        if (enter_tab_backspace(k.code)) {
            if (release) return {};
            if (!(k.mods & ~static_cast<u32>(K::kLocks))) return old_report(k, m);
        }
    }

    // CSI code:shifted:base ; mods:event ; text ; serial, each left out where nothing after it is said.
    const u32 code = m.flags & kKeysApart || all ? k.code : off_keypad(k.code);
    Form f = form_of(code);
    const bool chars = character(code);
    if (chars && (m.flags & kKeysAlternates) && k.native) f.number = k.native;
    const u32 mods = 1 + (chars && !all ? k.mods & ~static_cast<u32>(K::kLocks) : k.mods);
    const bool event = (m.flags & kKeysEvents) && k.event != K::kPress;
    const bool serial = (m.flags & kKeysSerials) && m.serial;
    std::string text;
    if (all && (m.flags & kKeysText) && !release)
        for (size_t i = 0; i < k.text.size();) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(k.text.data()) + i, k.text.size() - i);
            i += d.len;
            if (d.cp < 0x20 || (d.cp >= 0x7F && d.cp < 0xA0)) continue;
            text += (text.empty() ? "" : ":") + std::to_string(d.cp);
        }
    if (!k.code && text.empty()) return {};
    const bool second = mods > 1 || event || serial;
    std::string s = "\x1b[";
    if (f.number != 1 || second || !text.empty()) s += std::to_string(f.number);
    if (chars && (m.flags & kKeysAlternates)) {
        const u32 shifted = (k.mods & K::kShift) && k.shifted != f.number ? k.shifted : 0, base = k.base != f.number ? k.base : 0;
        if (shifted || base) s += ":" + (shifted ? std::to_string(shifted) : std::string());
        if (base) s += ":" + std::to_string(base);
    }
    if (second || !text.empty()) s += ";";
    if (second) s += std::to_string(mods);
    if (event) s += ":" + std::to_string(static_cast<int>(k.event));
    if (!text.empty() || serial) s += ";" + text;
    if (serial) s += ";" + std::to_string(m.serial);
    return s + f.end;
}

}  // namespace blit

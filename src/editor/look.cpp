#include "look.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

#include "utf8.hpp"

namespace blit {

namespace {

#if defined(__APPLE__)  // (symbols are a Mac's: elsewhere keys are named in words)
// A chord's parts, as the manual (docs/manual.md) writes them: "Cmd", "Shift", "P".
struct Named {
    std::string_view word;
    u32 symbol;
};
const Named kKeys[] = {
    {"Enter", 0x21A9},  {"Return", 0x21A9},   {"Esc", 0x238B},     {"Escape", 0x238B}, {"Tab", 0x21E5},
    {"Backspace", 0x232B}, {"Delete", 0x2326}, {"Up", 0x2191},     {"Down", 0x2193},   {"Left", 0x2190},
    {"Right", 0x2192},  {"PageUp", 0x21DE},   {"PageDown", 0x21DF}, {"Home", 0x2196},  {"End", 0x2198},
};

void append_utf8(std::string& out, u32 cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// One chord ("Cmd+Shift+P") in symbols, modifiers in Apple's order (⌃⌥⇧⌘).
std::string chord_symbols(std::string_view chord, Font& font) {
    bool ctrl = false, opt = false, shift = false, cmd = false;
    std::string_view key = chord;
    for (;;) {
        const size_t plus = key.find('+');
        if (plus == std::string_view::npos || plus + 1 >= key.size()) break;  // ("Cmd++" ends in the key +)
        const std::string_view mod = key.substr(0, plus);
        if (mod == "Cmd") cmd = true;
        else if (mod == "Ctrl") ctrl = true;
        else if (mod == "Option" || mod == "Alt") opt = true;
        else if (mod == "Shift") shift = true;
        else break;
        key.remove_prefix(plus + 1);
    }
    std::string out;
    if (ctrl) append_utf8(out, 0x2303);
    if (opt) append_utf8(out, 0x2325);
    if (shift) append_utf8(out, 0x21E7);
    if (cmd) append_utf8(out, 0x2318);
    for (const Named& n : kKeys)
        if (key == n.word) {
            if (font.can_draw(n.symbol)) append_utf8(out, n.symbol);
            else out += key;
            return out;
        }
    out += key;
    return out;
}
#endif

}  // namespace

std::string key_words(std::string_view keys) {
#if defined(__APPLE__)
    return std::string(keys);
#else
    std::string out;
    for (size_t at = 0; at < keys.size();) {
        if (keys.substr(at).starts_with("Cmd+")) {
            if (!out.ends_with("Ctrl+")) out += "Ctrl+";  // ("Cmd+Ctrl+": one Ctrl)
            at += 4;
        } else if (keys.substr(at).starts_with("Option+")) {
            out += "Alt+";
            at += 7;
        } else {
            out += keys[at++];
        }
    }
    return out;
#endif
}

std::string key_symbols(std::string_view keys, Font& font) {
    // (Symbols on a Mac, and only where they can all be drawn: else the
    // words, which elsewhere are Ctrl's and Alt's.)
#if !defined(__APPLE__)
    (void)font;
    return key_words(keys);
#else
    static constexpr u32 kMods[] = {0x2318, 0x21E7, 0x2325, 0x2303};
    for (const u32 m : kMods)
        if (!font.can_draw(m)) return std::string(keys);
    std::string out;
    size_t at = 0;
    while (at < keys.size()) {
        // A chord runs to a space ("Ctrl+Tab / Ctrl+Shift+Tab"); a comma
        // at its end ("F4, Shift+F4") is between chords, unless it is the
        // key itself ("Cmd+,").
        size_t end = keys.find(' ', at);
        if (end == std::string_view::npos) end = keys.size();
        std::string_view chord = keys.substr(at, end - at);
        const bool comma = chord.size() > 1 && chord.back() == ',' && chord[chord.size() - 2] != '+';
        if (comma) chord.remove_suffix(1);
        if (!chord.empty()) out += chord_symbols(chord, font);
        if (comma) out += ',';
        if (end < keys.size()) out += ' ';
        at = end + 1;
    }
    return out;
#endif
}

u32 hints_width(std::span<const Hint> hints, Font& font) {
    u32 w = 0;
    for (size_t i = 0; i < hints.size(); ++i) w += (i ? 3 : 0) + width_of(key_symbols(hints[i].first, font)) + 1 + width_of(hints[i].second);
    return w;
}

u32 put_hints(TextBox& box, Font& font, u32 row, u32 col, std::span<const Hint> hints) {
    for (size_t i = 0; i < hints.size(); ++i) {
        if (i) col += 3;
        col = put(box, font, row, col, key_symbols(hints[i].first, font), ink::kKey);
        col = put(box, font, row, col + 1, hints[i].second, ink::kHint);
    }
    return col;
}

std::vector<Hint> fit_hints(std::span<const Hint> hints, u32 cols, Font& font) {
    std::vector<Hint> out(hints.begin(), hints.end());
    auto moving = [](const Hint& h) {
        const std::string_view k = h.first, what = h.second;
        return what == "move" || what == "change" || what == "scroll" || k.starts_with("Up") || k.starts_with("Down") || k.starts_with("Left") || k.starts_with("Right") ||
               k == "Tab" || k == "j k";
    };
    while (!out.empty() && hints_width(out, font) > cols) {
        const auto it = std::ranges::find_if(out, moving);
        if (it != out.end()) out.erase(it);
        else out.pop_back();
    }
    return out;
}

u32 value_ink(std::string_view v) {
    while (!v.empty() && v.front() == ' ') v.remove_prefix(1);
    if (v.empty()) return kInkValueQuiet;
    // (A pointer with what it points at after it, lldb's: 0x... "text".)
    std::string_view head = v.substr(0, v.find(' '));
    const char c = v.front();
    if (c == '"' || c == '\'' || v.starts_with("L\"") || v.starts_with("u8\"") || v.starts_with("u\"") || v.starts_with("U\"") || v.starts_with("b'") || v.starts_with("f'"))
        return kInkValueString;
    static constexpr std::string_view kConsts[] = {"true", "false", "nullptr", "NULL", "None", "True", "False", "nil", "null", "NaN", "nan", "inf", "-inf", "Inf"};
    for (std::string_view k : kConsts)
        if (head == k) return kInkValueConst;
    if (c == '{' || c == '[' || c == '(' || c == '<' || v.starts_with("size=") || v.starts_with("std::")) return kInkValueQuiet;
    // A number: decimal, with a sign, a point, an exponent; or hexadecimal,
    // binary or octal; a char's value and its letter ("65 'A'") too.
    std::string_view n = head;
    if (!n.empty() && (n.front() == '-' || n.front() == '+')) n.remove_prefix(1);
    if (n.starts_with("0x") || n.starts_with("0X")) {
        const std::string_view digits = n.substr(2);
        if (!digits.empty() && digits.find_first_not_of("0123456789abcdefABCDEF'") == std::string_view::npos)
            return digits.size() >= 8 && head == n ? kInkValueAddress : kInkValueNumber;  // (eight digits or more, unsigned: an address)
        return kInkValuePlain;
    }
    if (!n.empty() && (std::isdigit(static_cast<unsigned char>(n.front())) || (n.front() == '.' && n.size() > 1))) {
        bool digit = false;
        for (const char d : n) {
            if (std::isdigit(static_cast<unsigned char>(d))) digit = true;
            else if (!std::strchr(".eE+-'_fFlLuUjb", d)) return kInkValuePlain;
        }
        if (digit) return kInkValueNumber;
    }
    return kInkValuePlain;
}

std::pair<std::string, std::string> value_and_type(std::string_view text) {
    // ("42  (int)": the type in brackets after two spaces, at the end.)
    if (text.ends_with(")"))
        if (const size_t at = text.rfind("  ("); at != std::string_view::npos && at > 0) {
            const std::string_view type = text.substr(at + 3, text.size() - at - 4);
            if (!type.empty() && type.find("  (") == std::string_view::npos) return {std::string(text.substr(0, at)), std::string(type)};
        }
    return {std::string(text), {}};
}

std::string fit_text(std::string_view s, u32 cols, bool path) {
    if (width_of(s) <= cols) return std::string(s);
    if (cols == 0) return {};
    const std::string_view dots = "\xE2\x80\xA6";  // …
    const u8* p = reinterpret_cast<const u8*>(s.data());
    Joiner j;  // (widths as width_of() counts them)
    if (!path) {
        // Characters from the start while they and the ellipsis fit.
        u32 w = 0;
        size_t i = 0;
        while (i < s.size()) {
            const Decoded d = decode_utf8(p + i, s.size() - i);
            const u32 cw = j.width(d.cp);
            if (w + cw + 1 > cols) break;
            w += cw;
            i += d.len ? d.len : 1;
        }
        return std::string(s.substr(0, i)) + std::string(dots);
    }
    // A path: its end, where the name is, after the ellipsis.
    std::vector<size_t> starts;  // (each character's first byte)
    std::vector<u8> widths;      // (and its width, after what is before it)
    for (size_t i = 0; i < s.size();) {
        starts.push_back(i);
        const Decoded d = decode_utf8(p + i, s.size() - i);
        widths.push_back(static_cast<u8>(j.width(d.cp)));
        i += d.len ? d.len : 1;
    }
    u32 w = 0;
    size_t k = starts.size();
    while (k > 0 && w + widths[k - 1] + 1 <= cols) w += widths[--k];
    // (Nothing of no width of its own right after the ellipsis: a mark, a
    // joiner or a selector whose character was cut off would be drawn over
    // the ellipsis, and an emoji joined to one would take cells. A name
    // written decomposed, as macOS's are, has marks.)
    while (k < starts.size() && widths[k] == 0) ++k;
    return std::string(dots) + std::string(s.substr(k < starts.size() ? starts[k] : s.size()));
}

void put_found(TextBox& box, Font& font, u32 row, u32 col, u32 room, std::string_view text, std::pair<u32, u32> at) {
    const auto inside = [](char c) { return (static_cast<u8>(c) & 0xC0) == 0x80; };  // (a character's second byte on)
    const auto width = [&](std::string_view s) { return static_cast<u32>(std::ranges::count_if(s, [&](char c) { return !inside(c); })); };
    const size_t to = std::min<size_t>(at.second, text.size()), from = std::min<size_t>(at.first, to);
    std::string_view found = text.substr(from, to - from);
    const u32 before = std::max(room / 4, std::min(room / 2, room > width(found) + 2 ? room - width(found) - 2 : 0));
    size_t cut = 0;
    if (const u32 all = width(text.substr(0, from)); all > before) {
        for (u32 over = all - before; over; --over)
            do ++cut;
            while (cut < from && inside(text[cut]));
        if (const size_t space = text.substr(cut, from - cut).find(' '); space != std::string_view::npos) cut += space + 1;  // (from a whole word on)
    }
    const std::string head = (cut ? "\xE2\x80\xA6" : "") + std::string(text.substr(cut, from - cut));
    put(box, font, row, col, fit_text(head + std::string(text.substr(from)), room), ink::kMuted);
    while (!found.empty() && width(head) + width(found) + (found.data() + found.size() < text.data() + text.size()) > room) found.remove_suffix(1);
    while (!found.empty() && static_cast<size_t>(found.data() - text.data()) + found.size() < text.size() && inside(found.data()[found.size()])) found.remove_suffix(1);
    if (!found.empty()) put(box, font, row, col + width(head), found, ink::kText);
}

std::vector<std::string> wrap_words(std::string_view text, u32 cols) {
    std::vector<std::string> out(1);
    while (!text.empty()) {
        const size_t space = text.find(' ');
        const std::string_view word = text.substr(0, space);
        text = space == std::string_view::npos ? std::string_view{} : text.substr(space + 1);
        if (!out.back().empty() && width_of(out.back()) + 1 + width_of(word) > cols) out.emplace_back();
        if (!out.back().empty()) out.back() += ' ';
        out.back() += fit_text(word, cols);
    }
    return out;
}

}  // namespace blit

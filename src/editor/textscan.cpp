// What a file's text is like as it opens (textscan.hpp): one pass over its
// bytes for its longest line, its line ends of each kind and its invisible
// characters.
#include "textscan.hpp"

#include <cstdio>

namespace blit {

u64 invisible_bytes(u32 cp) { return cp < 0x800 ? 2 : 3; }

bool bidi_control(u32 cp) { return (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069); }

bool invisible_char(u32 cp, bool start) {
    switch (cp) {
        case 0x00AD: case 0x200B: case 0x200C: case 0x200D: case 0x2060: return true;
        case 0xFEFF: return !start;
        default: return bidi_control(cp);
    }
}

std::string invisible_name(u32 cp) {
    const char* name = "invisible character";
    switch (cp) {
        case 0x00AD: name = "soft hyphen"; break;
        case 0x200B: name = "zero width space"; break;
        case 0x200C: name = "zero width non-joiner"; break;
        case 0x200D: name = "zero width joiner"; break;
        case 0x2060: name = "word joiner"; break;
        case 0xFEFF: name = "zero width no-break space"; break;
        case 0x202A: name = "left-to-right embedding"; break;
        case 0x202B: name = "right-to-left embedding"; break;
        case 0x202C: name = "pop directional formatting"; break;
        case 0x202D: name = "left-to-right override"; break;
        case 0x202E: name = "right-to-left override"; break;
        case 0x2066: name = "left-to-right isolate"; break;
        case 0x2067: name = "right-to-left isolate"; break;
        case 0x2068: name = "first strong isolate"; break;
        case 0x2069: name = "pop directional isolate"; break;
        default: break;
    }
    char code[16];
    std::snprintf(code, sizeof code, "U+%04X", cp);
    return std::string(name) + " (" + code + ")";
}

void TextScanner::hit(u32 cp, u64 at) {
    if ((cp == 0x200C || cp == 0x200D) && !lead_ascii_) return;  // (joining a script's letters, or an emoji's parts)
    if (!s_.invisible++) {
        s_.first_line = line_;
        s_.first_at = at;
        s_.first_cp = cp;
    }
    s_.bidi = s_.bidi || bidi_control(cp);
    if (every_) every_(at, cp);
}

void TextScanner::feed(std::string_view bytes) {
    const u8* const p = reinterpret_cast<const u8*>(bytes.data());
    const size_t n = bytes.size();
    u64 at = s_.bytes;
    for (size_t i = 0; i < n; ++i, ++at) {
        const u8 b = p[i];
        if (npend_) {
            if ((b & 0xC0) == 0x80) {  // (the pending character goes on)
                ++len_;
                if (npend_ == 1) {
                    const u8 lead = pend_[0];
                    npend_ = 0;
                    if (lead == 0xC2) {
                        if (b == 0xAD) hit(0xAD, lead_at_);
                    } else if ((lead == 0xE2 && (b == 0x80 || b == 0x81)) || (lead == 0xEF && b == 0xBB)) {
                        pend_[1] = b;
                        npend_ = 2;
                    }
                    continue;
                }
                npend_ = 0;
                const u32 cp = (static_cast<u32>(pend_[0] & 0x0F) << 12) | (static_cast<u32>(pend_[1] & 0x3F) << 6) | (b & 0x3F);
                if (invisible_char(cp, start_ && lead_at_ == 0)) hit(cp, lead_at_);
                continue;
            }
            npend_ = 0;  // (broken off: this byte read afresh)
        }
        if (b == '\n') {
            const u64 len = len_ - (cr_ ? 1 : 0);
            ++(cr_ ? s_.crlf : s_.lf);
            if (len > s_.longest) s_.longest = len, s_.longest_line = line_;
            ++line_;
            len_ = 0;
            cr_ = false;
            ascii_ = true;
            continue;
        }
        cr_ = b == '\r';
        ++len_;
        if (b < 0x80) {
            ascii_ = true;
        } else if (b >= 0xC0) {  // (a character's first byte)
            lead_ascii_ = ascii_;
            ascii_ = false;
            if (b == 0xC2 || b == 0xE2 || b == 0xEF) {  // (where every invisible character counted starts)
                pend_[0] = b;
                npend_ = 1;
                lead_at_ = at;
            }
        }
    }
    s_.bytes = at;
}

TextScan TextScanner::finish() {
    s_.lines = line_ + (len_ > 0 ? 1 : 0);
    if (len_ > s_.longest) s_.longest = len_, s_.longest_line = line_;
    return s_;
}

TextScan scan_text(std::string_view text, bool from_start) {
    TextScanner s(from_start);
    s.feed(text);
    return s.finish();
}

}  // namespace blit

#include "escapes.hpp"

namespace blit {

EscapeScan::Got EscapeScan::end_osc() {
    if (!is_osc_ || !most_) return kSkip;
    ended_.swap(osc_);
    osc_.clear();
    return kOsc;
}

EscapeScan::Got EscapeScan::take(char ch) {
    const u8 c = static_cast<u8>(ch);
    Got got = kSkip;
    if (at_ == kNone) {
        if (c != 0x1B) return kText;
        at_ = kEsc;
        return kSkip;
    }
    if (at_ == kString) {  // (to BEL, or ESC and a backslash)
        if (c == 0x07) {
            at_ = kNone;
            return end_osc();
        }
        if (c == 0x1B) at_ = kStringEsc;
        else if (is_osc_ && osc_.size() < most_) osc_ += ch;
        return kSkip;
    }
    if (at_ == kStringEsc) {  // (another sequence ends it as well)
        got = end_osc();
        at_ = kEsc;
        if (c == '\\') {
            at_ = kNone;
            return got;
        }
    }
    if (c == 0x1B) {
        at_ = kEsc;
        return got;
    }
    if (c == 0x18 || c == 0x1A) {
        at_ = kNone;
        return got;
    }
    if (c < 0x20) return got == kOsc ? got : kText;
    if (at_ == kCsi) {
        if (c >= 0x40 && c <= 0x7E) at_ = kNone;
        return got;
    }
    if (c <= 0x2F) {  // (ESC ( B and the like: more to come)
        at_ = kEscMore;
        return got;
    }
    if (at_ == kEscMore || c == 0x7F) {
        if (c != 0x7F) at_ = kNone;
        return got;
    }
    if (c == '[') {
        at_ = kCsi;
    } else if (c == ']' || c == 'P' || c == '_' || c == '^' || c == 'X') {
        at_ = kString;
        is_osc_ = c == ']';
    } else {
        at_ = kNone;
    }
    return got;
}

std::string without_escapes(std::string_view s, bool no_cr) {
    std::string out;
    out.reserve(s.size());
    EscapeScan scan;
    for (const char c : s)
        if (scan.take(c) == EscapeScan::kText && !(no_cr && c == '\r')) out += c;
    return out;
}

size_t escape_end(std::string_view s, size_t at) {
    EscapeScan scan;
    while (at < s.size()) {
        (void)scan.take(s[at++]);
        if (!scan.inside()) break;
    }
    return at;
}

}  // namespace blit

#pragma once
// A terminal's escape sequences found in what a program writes, for what
// reads that text and does not draw it (term.cpp does): colours, a title, a
// link, a character set chosen. One scanner, so that a sequence cut in two
// between reads, or of a kind seldom seen, is left out alike everywhere.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// Told each byte in turn; it keeps where it is in a sequence between them.
// As a terminal does: a control (a newline) in the middle of one is acted
// on, not part of it; CAN and SUB end it; an ESC begins another.
class EscapeScan {
public:
    enum Got : u8 {
        kText,  // not of a sequence: a character, or a control
        kSkip,  // of one
        kOsc,   // of one too, and an operating system command (a title, a link, blit's own words) has just ended: osc()
    };
    // `osc_most`: bytes kept of an operating system command (0: none, and none is told of).
    EscapeScan() = default;
    explicit EscapeScan(size_t osc_most) : most_(osc_most) {}

    Got take(char ch);
    bool inside() const { return at_ != kNone; }
    const std::string& osc() const { return ended_; }

private:
    Got end_osc();
    enum At : u8 { kNone, kEsc, kEscMore, kCsi, kString, kStringEsc } at_ = kNone;
    bool is_osc_ = false;
    size_t most_ = 0;
    std::string osc_, ended_;  // (the one being read; the last that ended)
};

// The text without its sequences (`no_cr`: nor its carriage returns).
std::string without_escapes(std::string_view s, bool no_cr = false);

// Just past the sequence that begins at s[at] (an ESC); the text's end if it
// is cut short.
size_t escape_end(std::string_view s, size_t at);

}  // namespace blit

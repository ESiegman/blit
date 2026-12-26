#pragma once
// A file sent to a serial port's device a line at a time, for one that
// takes them no faster (a bootloader's or a shell's prompt, a G-code
// sender's machine, a device that writes each line to its flash): each line
// ended as Return is sent, then a wait, or until the device shows its prompt
// again. No port and no clock here: termtabs.cpp's reader asks for the next
// line and says when one has gone and what came.
#include <optional>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// What is waited for after each line: so long, or a text at the end of what the device says.
struct LineWait {
    int ms = 0;
    std::string prompt;  // ("" none: the time)
    bool operator==(const LineWait&) const = default;
};
// As typed: "20", "20 ms", "0.5 s"; anything else is the prompt, as the
// device shows it (in quotes, one that is a number, or that ends with spaces
// that are part of it). False: nothing typed, or a wait of
// over a minute.
bool line_wait_parse(std::string_view typed, LineWait* out);

class LinePace {
public:
    // `text`'s lines, each to be ended with `ret`, on a port that takes `bits`
    // a byte at `baud` (its time on the wire is not part of the wait).
    LinePace(std::string text, std::string ret, LineWait wait, u32 baud, u32 bits);

    // The next line, if it is due now ("" for none yet, or no more).
    std::string next(u64 now_ns);
    // The last one next gave has been taken by the port, whole.
    void gone(u64 now_ns);
    // What the device said.
    void heard(std::string_view bytes);

    bool over() const { return !going_ && !waiting_ && at_ >= text_.size(); }  // every line has gone
    bool late(u64 now_ns) const { return waiting_ && !wait_.prompt.empty() && !shown_ && now_ns >= due_; }  // its prompt has not come
    int wait_ms(u64 now_ns) const;                                             // until next, late or over has something new to say (-1: nothing to wait for)
    size_t left() const { return text_.size() - at_; }                         // bytes of the text not given yet
    size_t lines() const { return lines_; }                                    // lines given
    const std::string& prompt() const { return wait_.prompt; }

    static constexpr int kPromptMs = 10'000;  // (a prompt that has not come by then does not)

private:
    std::string text_, ret_;
    LineWait wait_;
    u64 byte_ns_ = 0;
    size_t at_ = 0, lines_ = 0, sent_ = 0;
    bool going_ = false;    // a line given, not gone yet
    bool waiting_ = false;  // gone, and waited after, until due_ (or the prompt)
    bool shown_ = false;
    u64 due_ = 0;
    std::string tail_;  // the end of what has come since the line was given
};

}  // namespace blit

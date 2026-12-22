#pragma once
// The keys shown while presenting: the last ones pressed, as people read
// them ("Cmd+Shift+P", "\ u p", "j ×12"), gone a moment after the last.
// Kept here apart from the window (tests/keyshow_test.cpp): App says which
// keys may be shown at all (never a password's, never a terminal's:
// App::keys_private, appfocus.cpp) and draws the line.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class KeyShow {
public:
    static constexpr u64 kPauseNs = 1'500'000'000;  // a key this long after the last begins a new line
    static constexpr u64 kStayNs = 2'000'000'000;   // the line stays whole this long after its last key,
    static constexpr u64 kFadeNs = 400'000'000;     // then fades over this

    // Text typed (UTF-8). `typing`: into a text or a box, its letters run
    // together ("hello"); else each is a command's key, apart ("d i w").
    void text(std::string_view utf8, bool typing, u64 now);
    // A key by its name, with what is held ("Ctrl+W", "Esc").
    void chord(std::string name, u64 now);
    void clear() { keys_.clear(); }

    // The line, at most `cols` columns of it (its end, after an ellipsis).
    std::string line(u32 cols) const;
    bool empty() const { return keys_.empty(); }
    // 1 while it stays, down to 0 as it fades; and how long until it begins
    // to fade or, fading, until it is gone (ms; -1: nothing is shown).
    float strength(u64 now) const;
    int wait_ms(u64 now) const;

private:
    struct Key {
        std::string name;
        bool run = false;  // a letter typed: joined to the one beside it
        u32 times = 1;
    };
    void press(std::string name, bool run, u64 now);
    std::vector<Key> keys_;
    u64 last_ns_ = 0;
};

}  // namespace blit

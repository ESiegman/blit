#pragma once
// When the window's frames begin, and how far what moves goes in each: the
// display's refreshes are what both are counted in, not the moments the main
// loop happens to wake at.
//
// The display's rate is what the system says it is until the frames that
// reached the screen say otherwise (shown()): 59.94 Hz where 60 was given, a
// compositor that shows every other one, or a display with a variable rate,
// which follows the frames (their gaps are no whole number of refreshes).
// Where the system says when the refreshes are (refresh(), a Mac's display
// link), frames begin just after one.
//
// While something moves, frames follow one another, one a refresh; while all
// that is left is a fade (a colour, nothing changing place), about 60 a
// second are enough, and a faster display is let slow down; with nothing
// moving there are none. No clock is read here, and nothing waited for:
// app.cpp does that, and tests/framepace_test.cpp plays the display.
#include <array>
#include <string>

#include "common.hpp"

namespace blit {

// What is moving: nothing, a fade alone, or something on its way somewhere.
enum class Motion : u8 { kNone, kFade, kMove };

class FramePacer {
public:
    // The display the window is on, as the system describes it: the time of
    // its fastest refresh (0: none is known, and nothing is held back), and
    // of its slowest where its rate varies (else 0, or the same).
    void display(u64 fastest_ns, u64 slowest_ns = 0);
    // A refresh the system has told of, and the time from it to the next.
    // (The first after a rest can be told some milliseconds wrong: what is
    // known of the refreshes from before says so.)
    void refresh(u64 at_ns, u64 period_ns);
    // Whether a display's refreshes are so long that each frame waiting for
    // its own is worth it (App::apply_present_mode).
    static bool slow(u64 period_ns) { return period_ns >= 1'000'000'000 / 76; }
    // Whether frames wait for their turn on the screen (vsync), so that one
    // begun a little ahead is shown in its own turn, or go up as they come.
    void queued(bool yes) { queued_ = yes; }

    // What moves from the next frame on.
    void motion(Motion m);
    Motion moving() const { return motion_; }

    // When the next frame may begin (at or before now: at once). soon: a
    // refresh after the last one, though all that moves is a fade (there is
    // something else to show).
    u64 due(u64 now_ns, bool soon = false) const;
    // It begins.
    void begin(u64 now_ns);
    // The window system held it back this long until there was room for it
    // (so the next needs no holding back here), or hardly.
    void held(u64 waited_ns);
    // How far, in seconds, what moves goes in the frame begun: a whole
    // number of refreshes, whatever moment in one it is now.
    double advance(u64 now_ns);

    // The frame begun was handed over, as the window's `frame`-th.
    void drawn(u64 frame);
    // The window's `frame`-th reached the screen at at_ns (0: it never did,
    // another took its place).
    void shown(u64 frame, u64 at_ns);

    // The display's time between refreshes as it is now known, and its rate.
    u64 period_ns() const { return link_ns_ ? link_ns_ : period_ns_; }
    // The same whatever its display link does now (slowed for a fade, say).
    u64 fastest_ns() const { return period_ns_; }
    double hz() const { return period_ns() ? 1e9 / static_cast<double>(period_ns()) : 0; }
    bool variable() const { return variable_; }
    // From the last frame shown having begun to it being on the screen.
    u64 delay_ns() const { return delay_ns_; }
    // Whether any frame's time on the screen has been heard of.
    bool measured() const { return measured_; }
    // Of the frames that followed one another, how many are known to have
    // been shown, and how many refreshes went by without the frame meant for
    // them: all told, and over the last kKept.
    static constexpr u32 kKept = 240;
    u64 judged() const { return judged_; }
    u64 dropped() const { return dropped_; }
    u32 recent() const { return static_cast<u32>(judged_ < kKept ? judged_ : kKept); }
    u32 recent_dropped() const;
    // Both from nothing again (a benchmark's start).
    void forget();
    // "120 Hz", "48 to 120 Hz, variable".
    std::string describe() const;

    // How many refreshes a fade's frame stands for: the most that leave it
    // 55 frames a second.
    static u32 fade_refreshes(u64 period_ns);

private:
    struct Drawn {
        u64 frame = 0;
        u64 at_ns = 0;   // when it began
        u64 gap_ns = 0;  // how long after the one before it is meant to be shown (0: it follows none)
        bool held = false, lost = false;
    };
    u64 gap_ns() const;
    u64 next_begin(u64 gap) const;
    u64 ahead(u64 gap) const;
    void measure();

    u64 said_ns_ = 0, slowest_ns_ = 0;  // the display's, as the system gave them
    u64 period_ns_ = 0;                 // and as measured
    u64 link_at_ns_ = 0, link_ns_ = 0;  // the last refresh told of, and its length
    bool told_ = false;                 // any was, of this display
    u32 odd_ = 0;                       // those in a row that did not follow from the ones before
    bool variable_ = false, queued_ = false, held_ = false, measured_ = false;
    Motion motion_ = Motion::kNone;

    u64 begun_ns_ = 0;  // the last frame's turn (0: none yet)
    u64 began_ns_ = 0;  // and when it was taken
    u64 delay_ns_ = 0;
    u64 clock_ns_ = 0;  // where the motion has got to (0: it has not begun)
    u64 stepped_ns_ = 0;

    std::array<Drawn, 16> drawn_{};
    u64 last_drawn_ = 0, last_shown_ = 0, last_shown_ns_ = 0;
    bool follows_ = false;  // the frame begun follows the one before it
    std::array<u64, 32> gaps_{};  // the last frames' times on the screen, a refresh each
    u32 gap_count_ = 0;
    std::array<u8, kKept> late_{};
    u64 judged_ = 0, dropped_ = 0;
};

}  // namespace blit

#pragma once
// What the performance HUD shows (appperfhud.cpp draws it), and the last
// commands, which a crash report of blit's own carries (crash.cpp).
//
// The main thread's time, by what it was spent on: a Scope marks a stretch
// of it as a subsystem's (the input, the terminals, the language servers,
// Lua, files and git, the layout...), its own time without the stretches
// inside it that are marked as another's. Each frame drawn closes the time
// since the one before: kept for the last kFrames frames, with each one's
// whole (frame time). Timing is off unless the HUD is on (perf.hud): off, a
// Scope is a test of one flag, and reads no clock.
//
// The last commands (kRing of them, each with when it ran) are kept always:
// noting one copies its words into a slot made when blit started, and a
// crash writes them out with write(2) alone (crash_write), as a signal
// handler may.
#include <string_view>

#include "common.hpp"

namespace blit::perf {

// The subsystems. Those up to kOther are the main thread's work, a frame's
// time; kWait (the display, and the GPU being behind) and kIdle (nothing to
// do: waiting for an event) are not.
enum Sys : u8 { kInput, kTerminals, kLsp, kLua, kFiles, kLayout, kText, kGlyphs, kRender, kOther, kWait, kIdle, kCount };
inline constexpr int kWork = kOther + 1;  // (the ones a frame's time is the sum of)
const char* sys_name(Sys s);

inline constexpr u32 kFrames = 240;  // the frames kept
inline constexpr u32 kRing = 64;     // the commands kept
inline constexpr u32 kWords = 96;    // a command's words kept, at most (its NUL too)

extern bool g_on;  // (on(): read in every Scope)
inline bool on() { return g_on; }
// Timing from now on, or not; on, the frames kept before are let go.
void set_on(bool yes);
// The clock (the tests': one of their own; null, now_ns again).
void set_clock(u64 (*clock)());

// The time from here to its end the subsystem's (with on() only).
class Scope {
public:
    explicit Scope(Sys s) {
        if (g_on) enter(s);
    }
    ~Scope() {
        if (armed_) leave();
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    void enter(Sys s);
    void leave();
    bool armed_ = false;
    Sys prev_ = kOther;
};

// Time said to be a subsystem's that was measured elsewhere (the renderer's
// own figures: the glyphs it put in the atlas, out of what drawing took):
// `ns` of from's, up to all it has this frame, made to's.
void move(Sys from, Sys to, u64 ns);
// `ns` more of a subsystem's (the tests).
void charge(Sys s, u64 ns);
// A frame drawn: the time since the last one closed, and kept.
void frame_end();

// A frame-time figure over the frames kept, in ms.
struct Stats {
    double last = 0, avg = 0, p99 = 0, max = 0;
    u32 frames = 0;
};
Stats frame_stats();
// A subsystem's ms, the last frame's and on average over those kept.
double sys_last(Sys s);
double sys_avg(Sys s);
// The frames kept: how many, and the i-th's time (oldest first), in ms.
u32 frame_count();
double frame_ms(u32 i);
// Frames drawn in the last second.
u32 fps();

// The statistics of a row of numbers (the frame times): its last, its
// average, its 99th percentile (the value 99 in a hundred are at or under)
// and its largest. `scratch` takes n of them.
Stats stats_of(const float* v, u32 n, float* scratch);

// What a crash report says of the last frame and the memory: kept by App as
// it goes, timing on or not (a number each: cheap).
void note_frame(u64 frame_ns);
void note_memory(u64 resident, u64 peak);

// A command run (its name, as the command search lists it; "key Cmd+S" for
// a chord): its words copied into the ring, cut to kWords - 1 bytes, its
// control characters spaces. Allocates nothing.
void note_command(std::string_view what);
// The ring: how many were ever noted; the i-th of those kept, oldest first,
// and when (now_ns's clock); emptied (the tests).
u32 ring_noted();
u32 ring_kept();
bool ring_at(u32 i, u64* ns, std::string_view* text);
void ring_clear();

// The crash report's lines (crash.cpp): the last frame's time, the memory,
// then the commands kept, oldest first, each with how long before `now` it
// ran:
//     frame_us 2100
//     frames 5321
//     resident 190840832
//     peak 210763776
//     cmd 1532 Save
// Written to fd with write(2) alone, nothing allocated or locked: safe in a
// signal handler.
void crash_write(int fd, u64 now);

}  // namespace blit::perf

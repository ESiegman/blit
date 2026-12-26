#pragma once
// The time-axis bus (G1): one shared time cursor across the tabs that show
// time (waves and the PPK2's recordings, traces, serial and RTT logs), each
// with its own clock mapped onto the bus's, by a wall clock it states or by
// pairs of times lined up by hand or heard from a device, its offset and
// drift fitted; and a device's counter unwrapped. Pure: no window, no App
// (apptimebus.cpp drives it each frame and has the commands).
//
// Bus time is the host's wall clock, Unix ns (i64). A source is anything
// with a time cursor of its own, by an id it picks (a tab's Doc::id; a
// feature may pick any u64), in its own local ns: a dump's time from its
// start, a trace's, a log line's wall-clock time. A new source, in a few
// lines (what App::time_bus_sync does for each tab, each frame):
//
//     TimeBus& bus = view.time_bus();               // (ViewAccess)
//     if (!bus.find(id)) bus.join(id, "strace", TimeBus::Kind::kOther, map);
//     if (have_cursor) bus.observe(id, my_cursor_ns);   // moved by hand: published
//     if (const auto to = bus.follow(id)) {         // moved elsewhere: go there
//         my_cursor_ns = go_to(*to);
//         bus.shown(id, my_cursor_ns);              // (as it shows it: no echo)
//     }
//     ... bus.leave(id) when it closes.
//
// `map` is TimeMap{offset, 0, true} when the source knows when its time 0
// was by the wall clock (a PPK2 recording's VCD says so), or {} (unknown)
// when it does not (a simulation's time): then it neither publishes nor
// follows until it is aligned (align: its cursor now is the bus's cursor;
// twice, and its drift is fitted too) or linked by hand. Pairs heard from a
// device (defmt's target timestamps beside the host's) go to calibrate.
// Everything is on the main thread; a reader thread keeps a ClockTrack of
// its own and hands its pairs over.
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A source's clock to the bus's: bus = offset + local + local * drift (all
// ns; drift 0 is a clock as fast as the host's, 1e-6 one a ppm fast). For a
// counter in ticks of a rate not known, drift is ns a tick less one.
struct TimeMap {
    i64 offset = 0;
    double drift = 0;
    bool known = false;  // stated (a wall clock) or fitted, not merely the identity
    i64 to_bus(i64 local) const;
    i64 to_local(i64 bus) const;
    double drift_ppm() const { return drift * 1e6; }
};

struct TimePair {
    i64 local = 0, bus = 0;
};

// The map through pairs: none, unknown (the identity); one, its offset
// alone; two or more, offset and drift by least squares (about the pairs'
// middle, for precision), a pair far off the rest (more than five times
// their median distance from the line, and a microsecond) left out once.
// known is set for one or more.
TimeMap time_fit(std::span<const TimePair> pairs);

// A counter read again and again, unwrapped into one that goes on: `bits`
// its width (0: not known, taken at its first wrap as the narrowest of 8,
// 16, 24 and 32 bits that held the reading before it, when that reading
// was in the top half of their range). A step down of more than half its
// range is a wrap; a smaller one is jitter (the value goes back as much,
// never below 0).
struct CounterUnwrap {
    u32 bits = 0;
    u64 last = 0;   // the last raw reading
    u64 value = 0;  // the last unwrapped
    u64 wraps = 0;
    bool started = false;
    u64 next(u64 raw);
    static u64 span(u32 bits);  // 2^bits (0 for 64: the whole of u64)
};

// Ticks at `hz` as ns, without overflow (rounded down; hz 0: 0).
u64 ticks_to_ns(u64 ticks, u64 hz);

// A device's clock heard beside the host's (a reader thread's: it locks
// nothing itself): each reading of the device's counter (or time) with the
// host's wall-clock time it came at, unwrapped (in its own units: `ns_per`
// ns each, so that a microsecond count wraps as one), kept as pairs in ns
// (thinned to kMost, every other dropped, so they still span the whole
// time), gen counting changes. A reading far off the fit so far (a quarter
// second: the device was reset) starts it again.
struct ClockTrack {
    CounterUnwrap unwrap;
    std::vector<TimePair> pairs;
    u64 gen = 0, resets = 0;
    TimeMap fit;     // (the fit a reading is checked against: again every 32)
    u32 since = 0;
    bool ticks = false;  // (its readings are a count at a rate not known, not a time)
    static constexpr size_t kMost = 2048;
    void add(u64 raw, i64 host_ns, u64 ns_per = 1);
    void reset();
};

// A target's timestamp as defmt (or a log) prints it: "123456" a count
// (ticks, *seconds false), "1.234567" seconds (as ns in *value, seconds
// true), "00:01:02.345" hours, minutes and seconds (as ns). False for
// anything else.
bool target_time_parse(std::string_view text, u64* value, bool* seconds);
// And into a ClockTrack: a count as it is; a time in seconds as the
// microseconds it was counted in, where it is whole ones (defmt's
// {=u32:us} wraps as a 32-bit count of them), else as ns.
void clock_track_add(ClockTrack& track, std::string_view target_ts, i64 host_ns);

// The wall-clock time a dump's time 0 was, from a VCD's header: a $comment
// with unix_ns=NANOSECONDS in it (the PPK2's helper writes one) before
// $enddefinitions. False when there is none.
bool vcd_time_origin(std::string_view head, i64* unix_ns);

// A length of time typed: "1.5 ms", "-20us", "3 s", "250" (ns), "2 min";
// units ns, us (µs), ms, s, min, h. False when it is not one.
bool duration_parse(std::string_view text, i64* ns);

// A bus time as the report writes it: a UTC date and time to the ns
// ("2026-12-20 03:44:01.123456789 UTC"), or a span from 0 where it is too
// early to be a date (a bus of simulations' times, linked without a wall
// clock).
std::string bus_time_text(i64 ns);

class TimeBus {
public:
    enum class Kind : u8 { kWave, kTrace, kLog, kClock, kOther };
    struct Source {
        u64 id = 0;
        std::string name;
        Kind kind = Kind::kOther;
        TimeMap base;  // as it joined: a wall clock it states, or unknown
        TimeMap map;   // as it is now (base, or fitted from pairs, nudged)
        std::vector<TimePair> pairs;  // lined up by hand (align), or heard (calibrate)
        bool heard = false;           // (pairs: calibrate's, replaced as they come)
        bool ticks = false;           // its own time is a device's count of ticks, not ns
        bool linked = false;          // publishes and follows
        // (The bus's: the cursor's gen it has seen, and its own cursor as
        // last observed or shown.)
        u64 seen = 0;
        i64 last = 0;
        bool has_last = false;
    };

    // A source joined (linked if its map is known; already joined: its name
    // and kind brought up to date, the rest kept), and let go of. The
    // reference lasts until the next join or leave.
    Source& join(u64 id, std::string name, Kind kind, TimeMap map);
    void leave(u64 id);
    Source* find(u64 id);
    const Source* find(u64 id) const;
    const std::vector<Source>& sources() const { return sources_; }

    // The shared cursor: whether there is one, where (bus ns), how many
    // times it has moved, and which source moved it last.
    bool has_cursor() const { return gen_ != 0; }
    i64 cursor() const { return cursor_; }
    u64 gen() const { return gen_; }
    u64 cursor_from() const { return from_; }
    // The cursor moved by source `from` to its local time (false: it is not
    // joined or not linked), or to a bus time by anything else (from 0).
    bool set_cursor(u64 from, i64 local);
    void set_bus_cursor(i64 bus);

    // Each frame, for each source with a cursor: what it shows now. True
    // when it moved since it was last observed or shown (by hand), and so
    // was published (if it is linked). The first observation only notes it.
    bool observe(u64 id, i64 local);
    // The local time a linked source is to go to, once for each move of the
    // cursor by another (none: nothing new, or not linked); then shown().
    std::optional<i64> follow(u64 id);
    void shown(u64 id, i64 local);

    // Linked by hand (on: it goes to the cursor at the next follow).
    void link(u64 id, bool on);
    // Its cursor now (local) lined up with the bus's cursor: a pair added
    // (one at the same local time replaced; 64 kept), the map fitted again,
    // linked. False (why) with no cursor, or none to line up with but its own.
    bool align(u64 id, i64 local, std::string* why);
    // Pairs heard from a device, in place of those before; fitted. ticks: its
    // time is a count at a rate not known.
    void calibrate(u64 id, std::vector<TimePair> pairs, bool ticks = false);
    // Its offset moved by `by` ns (its cursor's time on the bus later).
    void nudge(u64 id, i64 by);
    // Back to its base map, pairs gone (linked as at joining).
    void clear(u64 id);

    // How fast its clock goes, as fitted: "+100.000 ppm", or "30517.578125 ns a tick".
    static std::string rate_text(const Source& s);
    // Markdown for a page: the cursor, then each source's clock, offset,
    // drift, pairs, and where the cursor is in its time.
    std::string report() const;

private:
    std::vector<Source> sources_;
    i64 cursor_ = 0;
    u64 gen_ = 0, from_ = 0;
};

}  // namespace blit

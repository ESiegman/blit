// The time-axis bus (timebus.hpp): clocks fitted (offset, drift in ppm,
// noise, a bad pair), counters unwrapped (8, 16, 24 and 32 bits, jitter,
// many wraps, a width learned), ticks as ns, a device's clock tracked (and
// reset), the times read and written, and the shared cursor: its
// generations, linked and unlinked sources, aligning twice for drift.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "timebus.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failed;
}

static void same(const char* what, long long got, long long want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got  %lld\n    want %lld\n", what, got, want);
    ++failed;
}

static void same_s(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got  %s\n    want %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static void near(const char* what, double got, double want, double within) {
    if (std::fabs(got - want) <= within) return;
    std::printf("FAIL: %s\n    got  %.9g\n    want %.9g (within %g)\n", what, got, want, within);
    ++failed;
}

static void has(const char* what, const std::string& text, const std::string& want) {
    if (text.find(want) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to find %s in\n%s\n", what, want.c_str(), text.c_str());
    ++failed;
}

static const i64 kT0 = 1'766'000'000'000'000'000ll;  // (December 2025, in Unix ns)

static void fits() {
    TimeMap none = time_fit({});
    check("no pairs: unknown", !none.known);
    same("no pairs: the identity", none.to_bus(1234), 1234);

    const std::vector<TimePair> one{{1000, kT0 + 1000 + 500}};
    TimeMap m1 = time_fit(one);
    check("one pair: known", m1.known);
    same("one pair: its offset", m1.offset, kT0 + 500);
    near("one pair: no drift", m1.drift, 0, 0);

    // A clock 50 ppm fast, its time 0 at kT0 + 3 ms: ten readings a second apart.
    std::vector<TimePair> p;
    for (i64 i = 0; i < 10; ++i) {
        const i64 local = i * 1'000'000'000ll;
        p.push_back({local, kT0 + 3'000'000 + local + local / 20'000});
    }
    TimeMap m = time_fit(p);
    near("drift in ppm", m.drift_ppm(), 50, 1e-6);
    near("offset", static_cast<double>(m.offset - kT0), 3'000'000, 1);
    same("to_bus at 5 s", m.to_bus(5'000'000'000ll) - kT0, 3'000'000 + 5'000'000'000ll + 250'000);
    same("to_local back", m.to_local(m.to_bus(7'123'456'789ll)), 7'123'456'789ll);

    // Absolute locals (a log's wall clock against another's): no precision lost to doubles.
    std::vector<TimePair> abs;
    for (i64 i = 0; i < 5; ++i) abs.push_back({kT0 + i * 1'000'000'000ll, kT0 + i * 1'000'000'000ll + 777});
    TimeMap ma = time_fit(abs);
    same("absolute locals: the offset to the ns", ma.to_bus(kT0 + 2'500'000'000ll) - (kT0 + 2'500'000'000ll), 777);

    // Noise of up to a microsecond either way: the drift still near 50 ppm.
    std::vector<TimePair> noisy;
    u64 seed = 12345;
    for (i64 i = 0; i < 200; ++i) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        const i64 jitter = static_cast<i64>(seed >> 33) % 2001 - 1000;
        const i64 local = i * 100'000'000ll;
        noisy.push_back({local, kT0 + local + local / 20'000 + jitter});
    }
    near("noise: drift", time_fit(noisy).drift_ppm(), 50, 0.2);

    // One reading badly off (a late USB packet): left out.
    std::vector<TimePair> bad = p;
    bad[4].bus += 40'000'000;
    near("a bad pair left out: drift", time_fit(bad).drift_ppm(), 50, 1e-6);
    near("a bad pair left out: offset", static_cast<double>(time_fit(bad).offset - kT0), 3'000'000, 1);

    // The same local time twice: no slope, the offset from their middle.
    const std::vector<TimePair> flat{{10, 110}, {10, 130}};
    TimeMap mf = time_fit(flat);
    same("no spread of local times: the mean offset", mf.offset, 110);
    near("and no drift", mf.drift, 0, 0);

    // Ticks of 1/32768 s against ns: the rate a tick fitted.
    std::vector<TimePair> ticks;
    for (i64 i = 0; i < 4; ++i) ticks.push_back({i * 32768, kT0 + i * 1'000'000'000ll});
    near("ticks: ns a tick", 1 + time_fit(ticks).drift, 1e9 / 32768.0, 1e-6);
}

static void unwraps() {
    for (const u32 bits : {8u, 16u, 24u, 32u}) {
        CounterUnwrap u;
        u.bits = bits;
        const u64 s = CounterUnwrap::span(bits);
        const u64 step = s / 3;
        u64 raw = s - 10, want = s - 10;
        same("the first reading as it is", static_cast<long long>(u.next(raw)), static_cast<long long>(want));
        for (int i = 0; i < 10; ++i) {  // (three steps a range: many wraps)
            raw = (raw + step) & (s - 1);
            want += step;
            if (u.next(raw) != want) {
                std::printf("FAIL: %u bits: step %d got %llu want %llu\n", bits, i, static_cast<unsigned long long>(u.value), static_cast<unsigned long long>(want));
                ++failed;
                break;
            }
        }
        check("wraps counted", u.wraps >= 3);
        // A little back (jitter) is not a wrap, even across 0.
        const u64 before = u.value;
        u.next((raw - 5) & (s - 1));
        same("jitter: back 5", static_cast<long long>(before - u.value), 5);
        u.next((raw + 7) & (s - 1));
        same("then on 12", static_cast<long long>(u.value - before), 7);
    }
    // Across 0 backwards, then forwards again.
    CounterUnwrap b;
    b.bits = 16;
    b.next(65530);
    b.next(4);    // (a wrap: +10)
    b.next(65534);  // (jitter back across it: -6)
    same("back across the wrap", static_cast<long long>(b.value), 65534);
    b.next(10);
    same("and on again", static_cast<long long>(b.value), 65536 + 10);

    // Width not known: learned at the first wrap.
    CounterUnwrap w;
    w.next(4'294'967'000ull);
    w.next(4'294'967'290ull);
    w.next(100);
    same("a 32-bit wrap learned", w.bits, 32);
    same("its value", static_cast<long long>(w.value), 4'294'967'296ll + 100);
    CounterUnwrap w16;
    w16.next(60000);
    w16.next(65000);
    w16.next(200);
    same("a 16-bit wrap learned", w16.bits, 16);
    same("its value", static_cast<long long>(w16.value), 65536 + 200);
    CounterUnwrap j;
    j.next(1000);
    j.next(990);
    same("not known, and low in its range: a step back is jitter", static_cast<long long>(j.value), 990);
    same("width still not known", j.bits, 0);
    CounterUnwrap z;
    z.next(3);
    z.next(10);
    same("never below 0", static_cast<long long>(z.value), 10);

    same("ticks to ns: 32768 Hz", static_cast<long long>(ticks_to_ns(32768, 32768)), 1'000'000'000ll);
    same("ticks to ns: 64 MHz", static_cast<long long>(ticks_to_ns(64, 64'000'000)), 1000);
    same("ticks to ns: no overflow", static_cast<long long>(ticks_to_ns(1ull << 62, 1'000'000'000ull)), static_cast<long long>(1ull << 62));
    same("ticks to ns: 0 Hz", static_cast<long long>(ticks_to_ns(5, 0)), 0);
}

static void tracks() {
    // A 32-bit microsecond counter (a target's defmt timestamps), 100 ppm slow, heard every 10 ms over a wrap.
    ClockTrack t;
    const u64 start_us = 4'294'000'000ull;  // (~1 s before its wrap)
    for (i64 i = 0; i < 300; ++i) {
        const i64 host = kT0 + i * 10'000'000ll;
        const u64 us = start_us + static_cast<u64>(i * 10'000 - i);  // (10 ms less 1 us each: 100 ppm slow)
        t.add(us & 0xffffffffull, host + (i % 3) * 200'000);  // (and up to 0.4 ms of latency)
    }
    same("no reset over the wrap", static_cast<long long>(t.resets), 0);
    same("wrapped once", static_cast<long long>(t.unwrap.wraps), 1);
    const TimeMap m = time_fit(t.pairs);
    near("its rate: 1000 ns a microsecond, 100 ppm slow", 1 + m.drift, 1000 * (1 / 0.9999), 1e-2);
    // The target reset: its counter back near 0, far off the fit.
    t.add(5000, kT0 + 300 * 10'000'000ll);
    same("a reset starts it again", static_cast<long long>(t.resets), 1);
    same("one pair after the reset", static_cast<long long>(t.pairs.size()), 1);

    // defmt's {=u32:us} printed as seconds: whole microseconds, wrapping as a 32-bit count of them.
    ClockTrack us;
    for (i64 i = 0; i < 40; ++i) {
        const u64 count = (4'294'000'000ull + static_cast<u64>(i) * 100'000) & 0xffffffffull;  // (0.1 s apart, over the wrap)
        char text[32];
        std::snprintf(text, sizeof text, "%llu.%06llu", static_cast<unsigned long long>(count / 1'000'000), static_cast<unsigned long long>(count % 1'000'000));
        clock_track_add(us, text, kT0 + i * 100'000'000ll);
    }
    same("seconds as whole microseconds: no reset over the wrap", static_cast<long long>(us.resets), 0);
    same("a 32-bit count of them learned", us.unwrap.bits, 32);
    check("a time, not a count", !us.ticks);
    ClockTrack count;
    clock_track_add(count, "123456", kT0);
    check("a count, not a time", count.ticks);
    near("their clock the host's", time_fit(us.pairs).drift_ppm(), 0, 1e-6);
    same("in ns", us.pairs.back().local - us.pairs.front().local, 39 * 100'000'000ll);

    ClockTrack many;
    for (i64 i = 0; i < 5000; ++i) many.add(static_cast<u64>(i) * 1000, kT0 + i * 1000);
    check("thinned to at most kMost", many.pairs.size() <= ClockTrack::kMost);
    same("still from the first", many.pairs.front().local, 0);
    same("to the last", many.pairs.back().local, 4999 * 1000);
}

static void texts() {
    u64 v = 0;
    bool sec = false;
    check("a count", target_time_parse("123456", &v, &sec) && v == 123456 && !sec);
    check("seconds", target_time_parse(" 1.234567 ", &v, &sec) && v == 1'234'567'000ull && sec);
    check("seconds to the ns", target_time_parse("0.000000001", &v, &sec) && v == 1);
    check("minutes and seconds", target_time_parse("01:02.5", &v, &sec) && v == 62'500'000'000ull && sec);
    check("hours, minutes and seconds", target_time_parse("1:00:00.000", &v, &sec) && v == 3'600'000'000'000ull);
    check("not a time", !target_time_parse("abc", &v, &sec) && !target_time_parse("", &v, &sec) && !target_time_parse("1.2.3", &v, &sec));

    i64 o = 0;
    check("a VCD's time origin", vcd_time_origin("$version x $end\n$comment blit ppk2 mode=ampere $end\n$comment blit time origin unix_ns=1766000000123456789 $end\n$timescale 1us $end\n$enddefinitions $end\n", &o) &&
                                     o == 1'766'000'000'123'456'789ll);
    check("none", !vcd_time_origin("$comment nothing $end\n$enddefinitions $end\n$comment unix_ns=5 $end\n", &o));

    i64 d = 0;
    check("1.5 ms", duration_parse("1.5 ms", &d) && d == 1'500'000);
    check("-20us", duration_parse("-20us", &d) && d == -20'000);
    check("µs", duration_parse("3 \xC2\xB5s", &d) && d == 3000);
    check("a bare number is ns", duration_parse("250", &d) && d == 250);
    check("2 min", duration_parse("2 min", &d) && d == 120'000'000'000ll);
    check("not one", !duration_parse("fast", &d) && !duration_parse("5 parsecs", &d) && !duration_parse("", &d));

    same_s("a date", bus_time_text(1'766'200'641'123'456'789ll), "2025-12-20 03:17:21.123456789 UTC");
    same_s("too early for a date: a span", bus_time_text(40'000), "40 \xC2\xB5s");
}

static void bus() {
    TimeBus b;
    TimeMap wall;
    wall.known = true;
    b.join(1, "ttyACM0", TimeBus::Kind::kLog, wall);  // (a log: local is the wall clock)
    TimeMap ppk;
    ppk.known = true, ppk.offset = kT0;
    b.join(2, "ppk2.vcd", TimeBus::Kind::kWave, ppk);  // (time 0 at kT0)
    b.join(3, "sim.vcd", TimeBus::Kind::kWave, {});      // (a simulation: not known)
    check("known: linked", b.find(1)->linked && b.find(2)->linked);
    check("not known: not linked", !b.find(3)->linked);
    check("no cursor yet", !b.has_cursor());

    // First observations only note where each is.
    check("first observation: nothing", !b.observe(1, kT0 + 500) && !b.observe(2, 0) && !b.observe(3, 0));
    check("still no cursor", !b.has_cursor());
    check("nothing to follow", !b.follow(2));

    // The log's cursor moved by hand: published, and the recording follows (in its own time), once.
    check("moved by hand", b.observe(1, kT0 + 2'000'000));
    same("the cursor", b.cursor(), kT0 + 2'000'000);
    same("one move", static_cast<long long>(b.gen()), 1);
    same("from the log", static_cast<long long>(b.cursor_from()), 1);
    const auto to = b.follow(2);
    check("the recording follows", to.has_value());
    same("to 2 ms into it", to.value_or(-1), 2'000'000);
    check("once", !b.follow(2));
    check("the mover does not follow itself", !b.follow(1));
    check("the simulation does not: not linked", !b.follow(3));
    b.shown(2, 2'000'000);
    check("shown: no echo", !b.observe(2, 2'000'000));

    // The simulation moved by hand: noted, not published.
    check("an unlinked source moved", b.observe(3, 77));
    same("the cursor stays", b.cursor(), kT0 + 2'000'000);

    // Aligned twice: offset, then drift (the simulation's clock 1000 ppm slow against the log's).
    std::string why;
    check("align: its 1 ms is the cursor", b.align(3, 1'000'000, &why));
    check("aligned: linked", b.find(3)->linked);
    same("one pair: the offset", b.find(3)->map.to_bus(1'000'000), kT0 + 2'000'000);
    b.observe(1, kT0 + 2'000'000 + 1'000'000'000ll);  // (the log a second later)
    b.follow(3);
    b.shown(3, 0);
    check("align again, a second on in the log, 999 ms on in its own", b.align(3, 1'000'000 + 999'000'000ll, &why));
    near("drift fitted", b.find(3)->map.drift_ppm(), (1000.0 / 999 - 1) * 1e6, 1e-3);
    same("two pairs", static_cast<long long>(b.find(3)->pairs.size()), 2);
    // Now it follows: the cursor half a second later in the log.
    b.observe(1, kT0 + 2'000'000 + 1'500'000'000ll);
    const auto sim_to = b.follow(3);
    near("the simulation to its own time there", static_cast<double>(sim_to.value_or(0)), 1'000'000 + 1'500'000'000 * 0.999, 2);
    // And it moves the others: its own time published through its map.
    b.shown(3, sim_to.value_or(0));
    check("the simulation moved by hand", b.observe(3, 1'000'000 + 999'000'000ll));
    near("the cursor at its second pair", static_cast<double>(b.cursor() - kT0), 2'000'000 + 1'000'000'000.0, 1);

    check("align with nothing new: why", !b.align(3, 5, &why) && why.find("last moved here") != std::string::npos);

    // Unlinked: neither follows nor publishes; linked again, to the cursor at once.
    b.link(2, false);
    b.observe(1, kT0 + 10'000'000);
    check("unlinked: does not follow", !b.follow(2));
    check("unlinked: moved, not published", b.observe(2, 5'000'000) && b.cursor() == kT0 + 10'000'000);
    b.link(2, true);
    same("linked again: to the cursor", b.follow(2).value_or(-1), 10'000'000);

    // Nudged: 1 ms later on the bus.
    b.nudge(2, 1'000'000);
    b.observe(1, kT0 + 20'000'000);
    same("nudged: 1 ms earlier in its own time", b.follow(2).value_or(-1), 19'000'000);

    // Cleared: back to its base; the simulation's alignment gone.
    b.clear(3);
    check("cleared: not linked, no pairs", !b.find(3)->linked && b.find(3)->pairs.empty() && !b.find(3)->map.known);

    // Heard pairs (a target's clock): fitted, in place of those before.
    b.join(4, "RTT target clock", TimeBus::Kind::kClock, {});
    b.calibrate(4, {{0, kT0}, {1'000'000, kT0 + 1'000'100}});
    near("calibrated: drift", b.find(4)->map.drift_ppm(), 100, 1e-6);
    check("heard", b.find(4)->heard);

    // How fast it goes: a time's rate against ours however far out, a count's as what a tick is.
    b.calibrate(4, {{0, kT0}, {1'000'000, kT0 + 1'020'000}});
    check("a clock 2% off is still a clock", TimeBus::rate_text(*b.find(4)) == "+20000.000 ppm");
    b.calibrate(4, {{0, kT0}, {1'000'000, kT0 + 1'000'100}}, true);
    check("a count at nearly our own rate is still a count", TimeBus::rate_text(*b.find(4)) == "1.0001 ns a tick");
    b.calibrate(4, {{0, kT0}, {1'000'000, kT0 + 1'000'100}});

    const std::string r = b.report();
    has("report: the cursor", r, "**The shared cursor:** " + bus_time_text(kT0 + 20'000'000) + ", moved there in ttyACM0");
    has("report: the log's row", r, "| ttyACM0 | log | yes | wall clock |");
    has("report: the recording's offset", r, "| ppk2.vcd | waves | yes | wall clock | 0 at ");
    has("report: the clock's drift", r, "| +100.000 ppm | 2 |");
    has("report: the simulation", r, "| sim.vcd | waves | no | its own, not lined up |");

    b.leave(2);
    check("left", !b.find(2));
    TimeBus empty;
    has("report: no cursor", empty.report(), "There is no shared cursor yet");

    // A source joining later does not jump to a cursor that moved before it came.
    TimeBus late;
    late.join(1, "a", TimeBus::Kind::kLog, wall);
    late.observe(1, 5), late.observe(1, 6);
    late.join(2, "b", TimeBus::Kind::kLog, wall);
    check("joined after: no jump", !late.follow(2));
    // A dump's wall clock read after it joined: taken, and linked.
    late.join(3, "c", TimeBus::Kind::kWave, {});
    late.join(3, "c", TimeBus::Kind::kWave, ppk);
    check("a wall clock learned later", late.find(3)->map.known && late.find(3)->linked);
}

int main() {
    fits();
    unwraps();
    tracks();
    texts();
    bus();
    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("timebus: all passed\n");
    return 0;
}

// A board's current from a PPK2's recording, a meter's CSV (three makes of
// columns) and an instrument's logged readings (powertrace.hpp); and what is
// made of it (powerlife.hpp): when it slept, what woke it by its log or by an
// input, and a battery's life against one worked out by hand.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "powerlife.hpp"
#include "powertrace.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failed;
}

static void same(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got  %s\n    want %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static void near(const char* what, double got, double want, double within) {
    if (std::fabs(got - want) <= within) return;
    std::printf("FAIL: %s\n    got  %.9g\n    want %.9g (within %g)\n", what, got, want, within);
    ++failed;
}

static const std::array<std::string, 8> kNoNames;
// 2026-12-23 14:02:03 UTC
static constexpr i64 kOrigin = 1'798'034'523'000'000'000;

// The known trace: 10 s, asleep at 5 uA but for 20 ms at 10 mA from 0.5 s
// on, once a second. By hand: 10 mA x 20 ms + 5 uA x 980 ms a second is
// 204.9 uA on average.
static constexpr double kMean = 204.9;
static double known_ua(int bin) { return bin % 10000 >= 5000 && bin % 10000 < 5200 ? 10000 : 5; }

static std::string known_ppk2(int bins = 100000, bool origin = true) {
    std::string v = "$version blit plot $end\n$comment blit ppk2 mode=ampere mv=3000 $end\n";
    if (origin) v += "$comment blit time origin unix_ns=" + std::to_string(kOrigin) + " $end\n";
    v += "$timescale 1us $end\n$scope module ppk2 $end\n$var real 64 a current_uA $end\n$var real 64 b lowest_uA $end\n$var real 64 c highest_uA $end\n$var wire 1 d D0 $end\n$var wire 1 e D1 $end\n$upscope $end\n$enddefinitions $end\n#0\n0d\n0e\n";
    char b[128];
    for (int i = 0; i < bins; ++i) {
        // (The PPK2's inputs change at a sample: D0 high while awake, D1 pressed for 1 ms at the third waking.)
        const int at = i % 10000;
        if (at == 5000) v += "#" + std::to_string(i * 100) + "\n1d\n";
        if (at == 5200) v += "#" + std::to_string(i * 100) + "\n0d\n";
        if (i == 24990) v += "#" + std::to_string(i * 100) + "\n1e\n";
        if (i == 25001) v += "#" + std::to_string(i * 100) + "\n0e\n";
        std::snprintf(b, sizeof b, "#%d\nr%.1f a\nr%.1f b\nr%.1f c\n", i * 100 + 90, known_ua(i), known_ua(i), known_ua(i));
        v += b;
    }
    return v;
}

static PowerTrace read(const std::string& text, const std::string& want = {}) {
    PowerTrace t;
    std::vector<std::string> others;
    std::string why;
    if (!power_trace_read(text, want, &t, &others, &why)) {
        std::printf("FAIL: not read: %s\n", why.c_str());
        ++failed;
    }
    return t;
}

static PowerConfig config(const std::string& json) {
    PowerConfig c;
    std::string why;
    if (!power_config_read(json, &c, &why)) {
        std::printf("FAIL: config not read: %s\n", why.c_str());
        ++failed;
    }
    return c;
}

static std::string config_no(const std::string& json) {
    PowerConfig c;
    std::string why;
    return power_config_read(json, &c, &why) ? "read" : why;
}

static std::string wakes_of(const PowerReport& r) {
    std::vector<std::string> all;
    for (const PowerWake& w : r.wakes) all.push_back(w.cause + " " + std::to_string(w.times));
    std::ranges::sort(all);
    std::string s;
    for (const std::string& w : all) s += (s.empty() ? "" : ", ") + w;
    return s;
}

static void meters() {
    const PowerConfig c = config(R"({ "battery": { "mAh": 230, "usable": 85, "self_discharge": 1 } })");
    // By hand: 230 mAh x 85% = 195,500 uAh; 1% of 230 mAh a year is 2300 uAh / 8766 h = 0.262 uA.
    const double hours = 230000 * 0.85 / (kMean + 2300.0 / 8766);
    auto life = [&](const char* what, const std::string& text, double volts) {
        const PowerTrace t = read(text);
        const PowerReport r = power_report(t, c, kNoNames, {});
        near(what, r.hours, hours, hours * 0.01);
        near("  its average", r.mean(), kMean, kMean * 0.01);
        near("  its volts", r.volts, volts, 1e-6);
        same("  ten wakings", wakes_of(r), "Not said 10");
        check("  asleep between them", r.slept && r.sleeps.size() == 1 && r.sleeps[0].times == 11 && r.periods.size() == 21);
        near("  each waking's charge", r.wakes.empty() ? 0 : r.wakes[0].each_uc(), 200, 2);
        double sum = 0;
        for (const PowerDrain& d : r.drains) sum += d.ua;
        near("  the drains are all of it", sum, r.battery_ua, r.battery_ua * 1e-6);
    };
    life("a PPK2's recording: its life as worked out by hand", known_ppk2(), 3);

    // The nRF Connect program's own export: milliseconds and microamps, eight inputs in a cell.
    std::string csv = "Timestamp(ms),Current(uA),D0-D7\n";
    char b[128];
    for (int i = 0; i < 100000; ++i) std::snprintf(b, sizeof b, "%.2f,%.3f,%s\n", i * 0.1, known_ua(i), known_ua(i) > 100 ? "10000000" : "00000000"), csv += b;
    life("the nRF Connect program's CSV", csv, 0);
    PowerTrace t = read(csv);
    check("its inputs, D0 first", t.inputs.size() == 8 && t.inputs[0].name == "D0" && t.inputs[0].edges.size() == 21 && t.inputs[7].edges.size() == 1);

    const PowerReport beside = power_report(t, {}, kNoNames, {});
    check("an input changes with the current of its row", beside.periods.size() > 1 && t.inputs[0].edges.size() > 1 && t.inputs[0].edges[1].first == beside.periods[1].from);

    // Another meter's: seconds, amps, volts, what it is before the headings.
    csv = "# a meter's export\n#time,current (A),voltage (V)\n";
    for (int i = 0; i < 100000; ++i) std::snprintf(b, sizeof b, "%.4f,%.9f,3.0000\n", i * 1e-4, known_ua(i) * 1e-6), csv += b;
    life("another meter's CSV, in amps", csv, 3);

    // With semicolons, decimal commas and dates.
    csv = "\xEF\xBB\xBFName;Board 4\r\n\r\n\"Time\";\"Main current (mA)\"\r\n";
    for (int i = 0; i < 100000; ++i) std::snprintf(b, sizeof b, "2026-12-23T14:02:%02d,%04dZ;%d,%06d\r\n", 3 + i / 10000, i % 10000, static_cast<int>(known_ua(i)) / 1000, static_cast<int>(known_ua(i) * 1000) % 1000000), csv += b;
    life("one with decimal commas and the time of day", csv, 0);
    t = read(csv);
    check("its time by the wall clock", t.timed && t.unix_ns == kOrigin);

    // Readings of a multimeter, logged by blit: amps, 50 a second.
    std::string vcd = "$comment MODEL_DMM, unix_ns=" + std::to_string(kOrigin) + " $end\n$timescale 1us $end\n$scope module DMM $end\n$var real 64 ! MEAS_CURR $end\n$upscope $end\n$enddefinitions $end\n";
    for (int i = 1; i <= 500; ++i) std::snprintf(b, sizeof b, "#%d\nr%.10g !\n", i * 20000, i % 50 == 26 ? 0.01 : 5e-6), vcd += b;
    life("a multimeter's readings", vcd, 0);
    check("a current is known in a dump by its header", power_trace_vcd(vcd) && power_trace_vcd(known_ppk2(1)) && !power_trace_vcd("$timescale 1ns $end\n$var wire 1 ! clk $end\n$enddefinitions $end\n"));
}

static void several() {
    const std::string rails = "$version blit plot $end\n$timescale 1us $end\n$scope module 3V3 $end\n$var real 64 a volts $end\n$var real 64 b amps $end\n$upscope $end\n$scope module 1V2 $end\n$var real 64 c volts $end\n$var real 64 d amps $end\n$upscope $end\n$enddefinitions $end\n"
                              "#0\nr3.3 a\nr0.1 b\nr1.2 c\nr0.2 d\n#1000000\nr3.3 a\nr0.1 b\nr1.2 c\nr0.2 d\n#2000000\nr3.3 a\nr0.3";
    PowerTrace t;
    std::vector<std::string> others;
    std::string why = "x";
    check("two rails: which is asked", !power_trace_read(rails, {}, &t, &others, &why) && why.empty() && others == std::vector<std::string>{"3V3.amps", "1V2.amps"});
    t = read(rails, "1V2.amps");
    near("the one chosen, with its own volts", t.volts, 1.2, 1e-9);
    near("a second of 200 mA", t.charge(0, 1), 200000, 1);
    check("a value cut short is left out", t.at.size() == 2);
    check("nothing yet", !power_trace_read("", {}, &t, &others, &why) && why == "nothing is recorded yet");
    check("no current", !power_trace_read("a,b\n1,2\n", {}, &t, &others, &why) && why.starts_with("no line of it names"));
    check("a header half written", !power_trace_read("$timescale 1us $end\n$var real", {}, &t, &others, &why) && why.starts_with("its header does not end"));
}

static PowerLogLine at(double s, const std::string& text) { return {kOrigin + static_cast<i64>(std::llround(s * 1e9)), text}; }

static void causes() {
    const PowerTrace t = read(known_ppk2());
    std::vector<PowerLogLine> log;
    for (int i = 0; i < 10; ++i) {
        // (Each comes some milliseconds late; the last sleep's after it slept.)
        log.push_back(at(i + 0.507, i == 3 ? "\x1b[0;32mI (3504) app: Wakeup caused by the button\x1b[0m" : i == 4 ? "wake-up reason: 0x5" : "Wakeup cause: 4"));
        log.push_back(at(i + 0.525, i == 7 ? "Entering standby" : "Entering Stop 2 mode"));
    }
    const PowerConfig c = config(R"({ "states": { "Stop 2": "6 uA", "Standby": "2 uA" }, "log": { "names": { "4": "RTC alarm" }, "bits": { "0x1": "UART", "0x4": "Radio" } } })");
    PowerReport r = power_report(t, c, kNoNames, log);
    same("what woke it, from the log", wakes_of(r), "RTC alarm 8, UART + Radio 1, button 1");
    std::string states;
    for (const PowerPeriod& p : r.periods)
        if (p.asleep) states += p.state + ";";
    same("each sleep's name", states, "Stop 2;Stop 2;Stop 2;Stop 2;Stop 2;Stop 2;Stop 2;Stop 2;Standby;Stop 2;Stop 2;");
    check("a sleep that draws more than it should is said", r.notes.size() == 1 && std::fabs(r.notes[0].first - 7.52) < 0.001 && r.notes[0].second == "Standby drew more than its 2.00 \xC2\xB5" "A in 1 of 1 time, 5.00 \xC2\xB5" "A at most.");

    // Said, and not done.
    r = power_report(t, {}, kNoNames, {at(0.515, "going to deep sleep"), at(2.0, "Wakeup from deep sleep")});
    check("the log's own word for a sleep", r.periods.size() > 2 && r.periods[2].state == "Deep sleep");
    same("where it woke from is no cause", wakes_of(r), "Not said 10");
    std::string stuck = "$comment unix_ns=" + std::to_string(kOrigin) + " $end\n$timescale 1ms $end\n$var real 64 a current_mA $end\n$enddefinitions $end\n";
    for (int i = 1; i <= 1000; ++i) stuck += "#" + std::to_string(i * 10) + "\nr" + (i <= 200 ? "0.004" : "8") + " a\n";
    r = power_report(read(stuck), {}, kNoNames, {at(4, "Entering STOP2")});
    check("a sleep that did not come is said", r.notes.size() == 1 && std::fabs(r.notes[0].first - 4) < 1e-6 && r.notes[0].second == "The board said it was going to sleep (STOP2), but its current stayed at 8.00 mA for 6.00 s.");
    same("without a clock no log is read", wakes_of(power_report(read(known_ppk2(100000, false)), {}, kNoNames, log)), "Not said 10");

    // By the inputs: what wakes it wired to one, asleep said by another, by the board's names too.
    r = power_report(t, config(R"({ "wakes": { "D1": "Button" } })"), kNoNames, {});
    same("an input that woke it", wakes_of(r), "Button 1, Not said 9");
    std::array<std::string, 8> names;
    names[0] = "awake";
    r = power_report(t, config(R"({ "sleep": { "input": "!awake" } })"), names, {});
    check("asleep by an input", r.why.empty() && r.periods.size() == 21 && r.threshold <= 0 && r.input == "!awake");
    near("its charge from edge to edge", r.wakes.empty() ? 0 : r.wakes[0].each_uc(), 200, 2);
    r = power_report(t, config(R"({ "sleep": { "input": "D7" } })"), names, {});
    same("an input there is not", r.why, "the recording has no input \"D7\" (\"sleep\"'s \"input\" in .blit/power.json)");
    r = power_report(t, config(R"({ "log": { "wake": "^W:(\\w+)$", "sleep": "^S[\\w-]{0,3}$" } })"), kNoNames, {at(1.51, "W:pin"), at(2.51, "Wakeup cause: 4")});
    same("a project's own words", wakes_of(r), "Not said 9, pin 1");
}

static void levels() {
    // A regulator's pulses, 0.2 ms each, are no wakings; one level is no sleep.
    std::string v = "$timescale 1us $end\n$var real 64 a current_uA $end\n$enddefinitions $end\n", flat = v, long_sleep = v;
    for (int i = 0; i < 50000; ++i) {
        const double noise = 1 + 0.4 * std::sin(i * 12.9898);
        v += "#" + std::to_string(i * 100) + "\nr" + std::to_string(i >= 30000 && i < 30100 ? 9000 : i % 500 < 2 ? 4000 : 4 * noise) + " a\n";
        flat += "#" + std::to_string(i * 100) + "\nr" + std::to_string(4 * noise) + " a\n";
        long_sleep += "#" + std::to_string(i * 100000LL) + "\nr" + std::to_string(i == 40000 ? 9000 : 4 * noise) + " a\n";
    }
    PowerReport r = power_report(read(v), {}, kNoNames, {});
    same("a regulator's pulses are part of its sleep", wakes_of(r), "Not said 1");
    r = power_report(read(flat), {}, kNoNames, {});
    check("one level: no sleep is made up", !r.slept && r.periods.size() == 1);
    r = power_report(read(flat), config(R"({ "sleep": { "below": "20 uA" } })"), kNoNames, {});
    check("but one that is given is", r.slept && r.periods.size() == 1);
    r = power_report(read(long_sleep), {}, kNoNames, {});
    same("one waking in an hour is found", wakes_of(r), "Not said 1");
}

static void use() {
    const PowerTrace t = read(known_ppk2());
    const PowerReport r = power_report(t, config(R"({ "wakes": { "D1": "Button" }, "battery": { "mAh": 1000 }, "use": { "Button": "20 a day", "*": "every 15 min", "Radio": "1 an hour" } })"), kNoNames, {});
    // By hand: 200 uC each; 96 + 20 a day is 23,200 uC a day, 0.26852 uA; asleep for all but 116 x 20 ms, 4.99987 uA.
    const double ua = 116 * 200.0 / 86400 + 5 * (1 - 116 * 0.02 / 86400);
    check("the pattern is followed", r.by_use);
    near("its average by hand", r.battery_ua, ua, ua * 0.01);
    near("its life by hand", r.hours, 1000000 / ua, 1000000 / ua * 0.01);
    check("what was not recorded is said", r.notes.size() == 1 && r.notes[0].second.starts_with("\"Radio\" is in \"use\", but it woke nothing"));
    check("the largest drain first", !r.drains.empty() && r.drains[0].what == "Asleep");
    double without = 0;
    for (const PowerDrain& d : r.drains)
        if (d.what == "Button") without = d.without_ua;
    near("without the button", without, 96 * 200.0 / 86400 + 5 * (1 - 96 * 0.02 / 86400), 0.01);

    const PowerReport more = power_report(t, config(R"({ "use": { "*": "every 10 ms" } })"), kNoNames, {});
    check("more than all of the time", !more.by_use && more.notes.size() == 1 && more.notes[0].second.ends_with("it asks for 200% of the time awake."));
    // A 3.7 V battery through a regulator at 90%: 204.9 uA x 3.0 / 3.7 / 0.9.
    const PowerReport buck = power_report(t, config(R"({ "battery": { "mAh": 100, "volts": 3.7, "efficiency": 90 } })"), kNoNames, {});
    near("through a regulator", buck.battery_ua, kMean * 3.0 / 3.7 / 0.9, 1);
    near("hours of a battery", battery_hours({.mah = 100, .usable = 50}, 1000), 50, 1e-9);

    const std::string md = power_markdown(r, config(R"({ "battery": { "mAh": 1000 } })"), "From `x`.");
    check("the page says its life first", md.starts_with("# Sleep, wakes and battery life\n\nFrom `x`.\n\n**A 1000 mAh battery lasts "));
    
    check("and each waking", md.find("| 2.500 s | Awake | 20.0 ms | 10.0 mA | Button |") != std::string::npos);
}

static void written() {
    // The dump written, read again.
    const PowerTrace t = read(known_ppk2());
    const PowerReport r = power_report(t, config(R"({ "wakes": { "D1": "The button" } })"), kNoNames, {});
    const std::string vcd = power_vcd(r, t);
    const PowerTrace again = read(vcd);
    near("the same charge", again.charge(0, 10), kMean * 10, 10);
    check("its clock, volts and inputs", again.timed && again.unix_ns == kOrigin - 10'000 && std::fabs(again.volts - 3) < 1e-9 && again.inputs.size() == 2 && again.inputs[0].edges.size() == 21);
    check("the states over it, at the edge", vcd.find("#2500000\nsAwake s\nsThe\xC2\xA0" "button w\n") != std::string::npos);
    long long last = -1;
    bool forward = true;
    for (size_t p = 0; (p = vcd.find("\n#", p)) != std::string::npos; ++p) {
        const long long now = std::atoll(vcd.c_str() + p + 2);
        forward &= now > last, last = now;
    }
    check("its times only go on", forward && last == 10'000'000);
}

static void words() {
    double v = 0;
    check("currents", current_parse("20 uA", &v) && std::fabs(v - 20) < 1e-9 && current_parse("1.5mA", &v) && std::fabs(v - 1500) < 1e-9 && current_parse("300 nA", &v) && std::fabs(v - 0.3) < 1e-9 && current_parse("2 \xC2\xB5" "A", &v) && std::fabs(v - 2) < 1e-9);
    check("no currents", !current_parse("20", &v) && !current_parse("uA", &v) && !current_parse("3 V", &v));
    auto rate = [](const char* s, double a_day) {
        double r = -1;
        return power_rate_parse(s, &r) && std::fabs(r * 86400 - a_day) < 1e-6 * std::max(1.0, a_day);
    };
    check("how often", rate("every 15 min", 96) && rate("20 a day", 20) && rate("4 per hour", 96) && rate("once a week", 1.0 / 7) && rate("3 times an hour", 72) && rate("never", 0) && rate("every hour", 24) && rate("2/minute", 2880));
    check("not how often", !power_rate_parse("often", &v) && !power_rate_parse("15 min", &v) && !power_rate_parse("every 0 s", &v) && !power_rate_parse("", &v));
    i64 ns = 0;
    std::string_view l = "[2026-12-23T15:02:03.250+01:00] hello";
    check("a time with its zone", wall_time_read(&l, &ns) && ns == kOrigin + 250'000'000 && l == "hello");
    l = "12:00:01 hello";
    check("no date, no time", !wall_time_read(&l, &ns) && l == "12:00:01 hello");
    ::setenv("TZ", "EST5", 1);
    ::tzset();
    const std::vector<PowerLogLine> log = power_log_read("2026-12-23 09:02:03.120 Wakeup cause: 4\nno time\n2026-12-23 09:02:04.000 Entering stop\n");
    check("a log's lines, by the clock here", log.size() == 2 && log[0].unix_ns == kOrigin + 120'000'000 && log[0].text == "Wakeup cause: 4");

    same("the example is read", config_no(kPowerConfigExample), "read");
    same("nothing said", config_no(""), "read");
    same("a name it has not", config_no(R"({ "battery": { "mah": 230 } })"), "\"battery\" has no \"mah\" (mAh, usable, self_discharge, volts, efficiency)");
    same("a battery with no size", config_no(R"({ "battery": { "usable": 80 } })"), "\"battery\" needs its \"mAh\"");
    same("a state with no unit", config_no(R"({ "states": { "Stop": 20 } })"), "The state \"Stop\" is a current, as \"20 uA\"");
    same("not a pattern", config_no(R"({ "log": { "wake": "(" } })"), "\"log\"'s \"wake\" is not a regular expression: (");
    same("not how often", config_no(R"({ "use": { "RTC": "often" } })"), "\"use\"'s \"RTC\" is how often, as \"every 15 min\", \"20 a day\" or \"never\"");
    check("not JSON", config_no("{").starts_with("is not JSON"));
}

int main() {
    meters();
    several();
    causes();
    levels();
    use();
    written();
    words();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

#pragma once
// What drains a battery: a board's current (powertrace.hpp) cut into the
// times it slept and the times it was awake, each sleep named, each waking
// with what woke the chip, and a battery's life worked out from how it was
// used. Pure: no window and no meter (apppower.cpp has the commands).
//
// When it slept is read from the current itself (a threshold between its
// two levels, or one that is given), or from a logic input the firmware
// drives. What woke it is read from the lines it logged, by the wall clock,
// or from an input wired to what wakes it. The project says how in
// .blit/power.json (docs/embedded.md, "Sleep, wakes and battery life");
// with none, the levels are found and the usual words of a log are known.
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "powertrace.hpp"

namespace blit {

struct PowerBattery {
    double mah = 0;             // (0: not given)
    double usable = 100;        // percent of it, before the board browns out
    double self_discharge = 0;  // percent of it, a year
    double volts = 0;           // with a switching regulator: the battery's own,
    double efficiency = 100;    // and percent of its power that reaches the board
};

struct PowerConfig {
    std::string signal;       // which current, where a recording has several
    double volts = 0;         // the board's, where the recording doesn't say
    // Asleep: below this many microamps (0: found), or while an input is
    // high ("D1") or low ("!D1"); a change shorter than this is none.
    double sleep_below = 0;
    std::string sleep_input;
    double shortest = 1e-3;
    // The sleep states, and the most each should draw.
    std::vector<std::pair<std::string, double>> states;
    // The lines a log says it with, as regular expressions (their first
    // group the state, or what woke it), and what it writes for a cause: as
    // it is written, or a bit of the number it is.
    std::string sleep_line, wake_line, log_file;
    std::vector<std::pair<std::string, std::string>> names;
    std::vector<std::pair<u64, std::string>> bits;
    double log_late = 0.25;  // seconds a line may come after what it is about
    // Inputs that wake the chip, and what each is.
    std::vector<std::pair<std::string, std::string>> wakes;
    PowerBattery battery;
    // How often each cause wakes it in use, a second ("*": any other).
    std::vector<std::pair<std::string, double>> use;
};
// .blit/power.json's text ("": nothing is said). False, and why.
bool power_config_read(const std::string& text, PowerConfig* out, std::string* why);
// "96 a day", "4 per hour", "every 15 min", "never", as times a second.
bool power_rate_parse(std::string_view text, double* per_second);
// The one blit offers to make.
extern const char* const kPowerConfigExample;

struct PowerLogLine {
    i64 unix_ns = 0;
    std::string text;
};
// The lines of a log kept in a file, those that start with a date and time.
std::vector<PowerLogLine> power_log_read(std::string_view text);

struct PowerPeriod {
    double from = 0, to = 0;  // seconds, of the recording's time
    bool asleep = false;
    std::string state;  // "Stop 2"; "Asleep" and "Awake" where nothing names it
    std::string woke;   // (awake) what woke it ("": nothing says)
    double uc = 0;      // microcoulombs
    double seconds() const { return to - from; }
    double mean() const { return seconds() > 0 ? uc / seconds() : 0; }
};

struct PowerSleep {
    std::string state;
    u32 times = 0;
    double seconds = 0, uc = 0;
};

struct PowerWake {
    std::string cause;
    u32 times = 0;
    double seconds = 0, uc = 0, longest = 0;
    // Of those, the ones recorded from waking to sleeping (all, where none is).
    u32 whole = 0;
    double whole_seconds = 0, whole_uc = 0;
    double each_seconds() const { return whole ? whole_seconds / whole : 0; }
    double each_uc() const { return whole ? whole_uc / whole : 0; }
};

// One of what the average current is made of.
struct PowerDrain {
    std::string what;
    double ua = 0;            // of the battery's average
    double without_ua = 0;    // the average if it were not there
};

struct PowerReport {
    std::string why;  // (nothing could be worked out: why)
    double seconds = 0, uc = 0;
    double volts = 0;
    double threshold = 0;     // the microamps between asleep and awake (0: an input says)
    std::string input;        // (that input)
    bool slept = false;
    std::vector<PowerPeriod> periods;
    std::vector<PowerSleep> sleeps;
    std::vector<PowerWake> wakes;  // the costliest first
    double held_seconds = 0, held_uc = 0;  // awake already as the recording began
    std::vector<std::pair<double, std::string>> notes;  // what does not add up (at a time; -1: none)
    bool log_placed = false;  // the recording's clock is known, so a log could be read beside it
    size_t log_lines = 0;     // the lines there were

    // The battery: the average it gives, by the pattern of use, and how long it lasts.
    bool by_use = false;
    double board_ua = 0;      // the board's average
    double battery_ua = 0;    // the battery's, through its regulator, and its self-discharge
    double hours = 0;         // (0: no battery is given)
    std::vector<PowerDrain> drains;  // the largest first
    double mean() const { return seconds > 0 ? uc / seconds : 0; }
};

// `names`: the board's own names for the inputs D0 to D7. `log`: what the
// board said, in order; `placed`: the trace's unix_ns lines up with it.
PowerReport power_report(const PowerTrace& t, const PowerConfig& c, const std::array<std::string, 8>& names, const std::vector<PowerLogLine>& log);
// Hours a battery lasts at an average of so many microamps.
double battery_hours(const PowerBattery& b, double battery_ua);

// As a page of Markdown, and as a dump: the current with rows under it for
// the state, what woke it, and the inputs.
std::string power_markdown(const PowerReport& r, const PowerConfig& c, const std::string& what);
std::string power_vcd(const PowerReport& r, const PowerTrace& t);

}  // namespace blit

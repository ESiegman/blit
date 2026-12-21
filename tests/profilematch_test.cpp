// Which theme and font profiles apply (profilematch.hpp): a display's name
// matched exactly or by a glob, time windows (crossing midnight, from or to
// alone, the whole day), days (the morning after counted as the day before),
// several in the order declared, none, and when it next changes. The clock
// and the display are given: no real display, no real time.
#include <cstdio>
#include <string>
#include <vector>

#include "profilematch.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static SettingsProfile prof(const char* name, const char* monitor, const char* from, const char* to, u8 days = 0) {
    SettingsProfile p;
    p.name = name;
    p.monitor = monitor;
    p.from = *from ? clock_parse(from) : -1;
    p.to = *to ? clock_parse(to) : -1;
    p.days = days;
    return p;
}

static LocalClock at(int wday, const char* hhmm) { return {wday, clock_parse(hhmm)}; }

static std::string names(const std::vector<SettingsProfile>& ps, const char* display, LocalClock now) {
    std::string out;
    for (const size_t i : profiles_matching(ps, display, now)) out += (out.empty() ? "" : ",") + ps[i].name;
    return out.empty() ? "-" : out;
}

static void monitors() {
    check("exact", display_match("DELL U2720Q", "DELL U2720Q") ? "y" : "n", "y");
    check("case ignored", display_match("dell u2720q", "DELL U2720Q") ? "y" : "n", "y");
    check("a glob", display_match("DELL*", "DELL U2720Q") ? "y" : "n", "y");
    check("a glob in the middle", display_match("*U27*Q", "DELL U2720Q") ? "y" : "n", "y");
    check("?", display_match("LG ?K", "LG 5K") ? "y" : "n", "y");
    check("not a prefix", display_match("DELL", "DELL U2720Q") ? "y" : "n", "n");
    check("another", display_match("LG*", "DELL U2720Q") ? "y" : "n", "n");
    check("empty: any", display_match("", "anything") ? "y" : "n", "y");
    check("a star alone matches the empty name", display_match("*", "") ? "y" : "n", "y");
    check("backtracking", display_match("*a*b", "aaab") ? "y" : "n", "y");
}

static void windows() {
    const std::vector<SettingsProfile> night{prof("night", "", "20:00", "07:00")};
    check("evening", names(night, "x", at(2, "21:30")), "night");
    check("right at from", names(night, "x", at(2, "20:00")), "night");
    check("after midnight", names(night, "x", at(3, "03:00")), "night");
    check("right at to: over", names(night, "x", at(3, "07:00")), "-");
    check("the day", names(night, "x", at(3, "12:00")), "-");
    const std::vector<SettingsProfile> day{prof("day", "", "09:00", "17:00")};
    check("inside", names(day, "x", at(1, "09:00")), "day");
    check("before", names(day, "x", at(1, "08:59")), "-");
    check("end", names(day, "x", at(1, "17:00")), "-");
    check("from alone: to midnight", names({prof("late", "", "22:00", "")}, "x", at(1, "23:59")), "late");
    check("from alone: not after midnight", names({prof("late", "", "22:00", "")}, "x", at(1, "00:30")), "-");
    check("to alone: from midnight", names({prof("early", "", "", "06:00")}, "x", at(1, "05:59")), "early");
    check("from equal to to: all day", names({prof("all", "", "08:00", "08:00")}, "x", at(1, "03:00")), "all");
    check("to 24:00", names({prof("eve", "", "18:00", "24:00")}, "x", at(1, "23:59")), "eve");
}

static void days() {
    const u8 fri = 1 << 5, sat = 1 << 6;
    const std::vector<SettingsProfile> friday_night{prof("fri", "", "20:00", "07:00", fri)};
    check("on the day", names(friday_night, "x", at(5, "22:00")), "fri");
    check("the morning after is still Friday's", names(friday_night, "x", at(6, "02:00")), "fri");
    check("Thursday night is not", names(friday_night, "x", at(4, "22:00")), "-");
    check("Friday morning is Thursday's night", names(friday_night, "x", at(5, "02:00")), "-");
    check("days alone", names({prof("weekend", "", "", "", static_cast<u8>(sat | 1))}, "x", at(0, "12:00")), "weekend");
    check("days alone, a weekday", names({prof("weekend", "", "", "", static_cast<u8>(sat | 1))}, "x", at(3, "12:00")), "-");
}

static void several() {
    const std::vector<SettingsProfile> ps{
        prof("office", "DELL*", "", ""),
        prof("night", "", "20:00", "07:00"),
        prof("laptop", "Built-in*", "", ""),
        prof("office night", "DELL*", "18:00", "23:00"),
    };
    check("in order, every one that holds", names(ps, "DELL U2720Q", at(1, "21:00")), "office,night,office night");
    check("the laptop at night", names(ps, "Built-in Retina Display", at(1, "21:00")), "night,laptop");
    check("none", names(ps, "LG 5K", at(1, "12:00")), "-");
    check("no profiles", names({}, "x", at(1, "12:00")), "-");
}

static void next_change() {
    check("none timed", std::to_string(profiles_next_change(std::vector<SettingsProfile>{prof("m", "DELL*", "", "")}, at(1, "12:00"))), "-1");
    const std::vector<SettingsProfile> night{prof("night", "", "20:00", "07:00")};
    check("to its from", std::to_string(profiles_next_change(night, at(1, "19:30"))), "30");
    check("to midnight first", std::to_string(profiles_next_change(night, at(1, "21:00"))), "180");
    check("to its to", std::to_string(profiles_next_change(night, at(1, "06:00"))), "60");
    check("at a boundary: the next one", std::to_string(profiles_next_change(night, at(1, "20:00"))), "240");
    check("the nearest of several", std::to_string(profiles_next_change(std::vector<SettingsProfile>{prof("a", "", "13:00", "14:00"), prof("b", "", "12:10", "")}, at(1, "12:00"))), "10");
}

int main() {
    monitors();
    windows();
    days();
    several();
    next_change();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

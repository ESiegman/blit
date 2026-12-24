// The day a task that repeats is due again (noterepeat.hpp).
#include "noterepeat.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>

namespace blit {

namespace {

using std::chrono::sys_days, std::chrono::days, std::chrono::year_month_day, std::chrono::year_month;

std::optional<sys_days> day_of(std::string_view s) {
    if (!note_date(s)) return std::nullopt;
    const auto num = [&](size_t at, size_t n) {
        int v = 0;
        for (const char c : s.substr(at, n)) v = v * 10 + (c - '0');
        return v;
    };
    return sys_days(year_month_day(std::chrono::year(num(0, 4)), std::chrono::month(static_cast<unsigned>(num(5, 2))), std::chrono::day(static_cast<unsigned>(num(8, 2)))));
}

std::string text_of(sys_days day) {
    const year_month_day d(day);
    const int y = static_cast<int>(d.year());
    if (y < 0 || y > 9999) return {};
    char out[32] = "";
    std::snprintf(out, sizeof out, "%04d-%02u-%02u", y, static_cast<unsigned>(d.month()), static_cast<unsigned>(d.day()));
    return out;
}

// The day `on` of a month, or its last where it has none.
sys_days in_month(year_month m, unsigned on) {
    const auto last = (m / std::chrono::last).day();
    return sys_days(m / std::min(std::chrono::day(on), last));
}

}  // namespace

NoteNext note_repeat_next(const NoteRepeat& rule, std::string_view due, std::string_view today) {
    const std::optional<sys_days> now = day_of(today);
    if (!now) return {};
    const std::optional<sys_days> was = rule.after ? std::nullopt : day_of(due);
    const sys_days from = was.value_or(*now), past = std::max(from, *now);
    const int n = static_cast<int>(std::max(rule.n, 1u));
    if (rule.unit == NoteRepeat::kNamed) {
        for (int i = 1; i <= 7; ++i)
            if (const sys_days d = past + days(i); rule.days >> std::chrono::weekday(d).c_encoding() & 1) return {text_of(d), 0};
        return {};
    }
    if (rule.unit <= NoteRepeat::kWeek) {
        const int step = rule.unit == NoteRepeat::kWeek ? n * 7 : n;
        return {text_of(from + days(((past - from).count() / step + 1) * step)), 0};
    }
    const year_month_day start(from), end(past);
    const unsigned on = rule.on ? rule.on : static_cast<unsigned>(start.day());
    const int step = rule.unit == NoteRepeat::kYear ? n * 12 : n;
    const year_month first = start.year() / start.month();
    // (From the last of its months not after `past`'s: at most two to look at.)
    for (int i = static_cast<int>((end.year() / end.month() - first).count()) / step;; ++i) {
        const sys_days d = in_month(first + std::chrono::months(i * step), on);
        if (d <= past) continue;
        const bool moved = static_cast<unsigned>(year_month_day(d).day()) != on;
        return {text_of(d), moved && !rule.on && !rule.after ? on : 0};
    }
}

std::string note_repeat_text(const NoteRepeat& rule) {
    static constexpr const char *kUnits[] = {"day", "week", "month", "year"}, *kDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    if (rule.unit == NoteRepeat::kNamed) {
        if (rule.days == 0b0111110) return "every weekday";
        std::string out;
        for (size_t i = 1; i <= 7; ++i)  // (from Monday)
            if (rule.days >> (i % 7) & 1) out += (out.empty() ? "every " : ", ") + std::string(kDays[i % 7]);
        return out;
    }
    const std::string unit = kUnits[rule.unit], many = std::to_string(rule.n) + " " + unit + "s";
    if (rule.after) return (rule.n == 1 ? "a " + unit : many) + " after it is done";
    return "every " + (rule.n == 1 ? unit : many) + (rule.on ? " on day " + std::to_string(rule.on) : "");
}

}  // namespace blit

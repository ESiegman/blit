// New notes from templates, and the days of the daily notes (notetemplate.hpp).
#include "notetemplate.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>

#include "notemd.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kFolder = "templates/", kDaily = "daily/";

// A day's noon here, `days` on (noon: no change of the clocks moves it to another day).
bool noon(std::string_view day, int days, std::tm* out) {
    if (!note_date(day)) return false;
    std::tm tm{};
    if (std::sscanf(std::string(day).c_str(), "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3) return false;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    tm.tm_mday += days;
    tm.tm_hour = 12;
    tm.tm_isdst = -1;
    if (std::mktime(&tm) == -1) return false;
    *out = tm;
    return true;
}

}  // namespace

std::string note_template_file(std::string_view name) { return std::string(kFolder) + std::string(name) + ".md"; }

bool note_is_template(std::string_view path) { return str_lower(path.substr(0, kFolder.size())) == kFolder; }

std::string note_time() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    char out[8] = "";
    std::strftime(out, sizeof out, "%H:%M", &tm);
    return out;
}

std::string note_day_plus(std::string_view day, int days) {
    std::tm tm{};
    if (!noon(day, days, &tm)) return {};
    char out[16] = "";
    std::strftime(out, sizeof out, "%Y-%m-%d", &tm);
    return out;
}

int note_days_between(std::string_view from, std::string_view to) {
    if (!note_date(from) || !note_date(to)) return 0;
    const auto days = [](std::string_view d) {
        const auto n = [&](size_t at, size_t len) {
            int v = 0;
            for (const char c : d.substr(at, len)) v = v * 10 + (c - '0');
            return v;
        };
        return std::chrono::sys_days(std::chrono::year(n(0, 4)) / n(5, 2) / n(8, 2));
    };
    return static_cast<int>((days(to) - days(from)).count());
}

std::string note_weekday(std::string_view day) {
    static constexpr const char* kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    std::tm tm{};
    return noon(day, 0, &tm) ? kDays[tm.tm_wday] : "";
}

NoteStart note_from_template(std::string_view text, std::string_view title, std::string_view day, std::string_view time) {
    NoteStart out;
    size_t cursor = std::string::npos;
    while (!text.empty()) {
        const size_t at = text.find("{{");
        const size_t end = at == std::string_view::npos ? at : text.find("}}", at + 2);
        if (end == std::string_view::npos) break;
        out.text += text.substr(0, at);
        const std::string name = str_lower(str_trim(text.substr(at + 2, end - at - 2)));
        if (name == "title") out.text += title;
        else if (name == "date") out.text += day;
        else if (name == "weekday") out.text += note_weekday(day);
        else if (name == "time") out.text += time;
        else if (name == "cursor") cursor = std::min(cursor, out.text.size());
        else {  // (not one of these: its braces are text, and there may be one inside)
            out.text += "{{";
            text.remove_prefix(at + 2);
            continue;
        }
        text.remove_prefix(end + 2);
    }
    out.text += text;
    const std::string_view before = std::string_view(out.text).substr(0, cursor);
    out.line = static_cast<u32>(std::ranges::count(before, '\n'));
    out.col = static_cast<u32>(before.size() - (before.rfind('\n') + 1));  // (none: npos + 1 is 0)
    return out;
}

std::string note_day_of(std::string_view path) {
    if (!note_file(path)) return {};
    const std::string_view day = note_title(path), folder = path.substr(0, path.size() - 3 - day.size());
    return note_date(day) && (folder == kDaily || folder.ends_with("/daily/")) ? std::string(day) : std::string();
}

std::string note_day_step(const std::vector<std::string>& have, std::string_view from, std::string_view today, bool after) {
    std::string best;
    auto look = [&](std::string_view day) {  // (days compare as text)
        if (after ? day > from && (best.empty() || day < best) : day < from && day > best) best = day;
    };
    for (const std::string& day : have) look(day);
    look(today);
    return best.empty() && after ? note_day_plus(from, 1) : best;
}

}  // namespace blit

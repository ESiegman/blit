// PlantUML's plans (plantuml.hpp): mindmaps, as Mermaid's; work breakdowns,
// as trees; and project (Gantt) charts, each task's dates worked out here
// from what is said of it, since Mermaid has no other way to say most of it.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <map>
#include <optional>

#include "plantuml.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// ---------------------------------------------------------------- mindmaps and work breakdowns

struct Item {
    int level = 1;
    std::string text, css, name;
    bool boxless = false;
    u32 line = 0;
    int parent = -1;
};

// The items of a mindmap or a work breakdown: "** text", "**_ text",
// "**[#red] text", "**: several lines;", "**(name) text", or marks set in
// by spaces. `other`: any line that isn't one.
template <class Other>
bool items_of(const PumlSource& p, std::vector<Item>* items, std::string* why, u32* at, Other other) {
    std::vector<int> indents;  // (of the single marks set in by spaces, outermost first)
    for (size_t k = 0; k < p.lines.size(); ++k) {
        const SayLine& l = p.lines[k];
        const std::string_view all = l.text, s = say_trim(all);
        const size_t in = static_cast<size_t>(s.data() - all.data());
        size_t n = 0;
        while (n < s.size() && s[n] == s[0]) ++n;
        if (s.empty() || std::string_view("*+-#").find(s[0]) == std::string_view::npos) {
            if (!other(s, l.no)) return *why = "an item is wanted (* its words): \"" + std::string(s.substr(0, 24)) + "\"", *at = l.no, false;
            continue;
        }
        Item it;
        it.line = l.no;
        if (n == 1) {
            while (!indents.empty() && indents.back() >= static_cast<int>(in)) indents.pop_back();
            indents.push_back(static_cast<int>(in));
            it.level = static_cast<int>(indents.size());
        } else {
            it.level = static_cast<int>(n);
        }
        std::string_view t = s.substr(n);
        for (bool more = true; more && !t.empty();) {
            more = false;
            if (t.starts_with("[#")) {
                const size_t e = t.find(']');
                if (e == std::string_view::npos) break;
                it.css = puml_colours(t.substr(1, e - 1));
                t = t.substr(e + 1), more = true;
            } else if (t[0] == '_') {
                it.boxless = true, t = t.substr(1), more = true;
            } else if ((t[0] == '<' || t[0] == '>') && (t.size() == 1 || t[1] == ' ' || t[1] == '_' || t[1] == '[' || t[1] == '(')) {
                t = t.substr(1), more = true;  // (which side: blit shares them out itself)
            } else if (t[0] == '(' && t.find(')') != std::string_view::npos && it.name.empty()) {
                const size_t e = t.find(')');
                it.name = std::string(t.substr(1, e - 1)), t = t.substr(e + 1), more = true;
            }
        }
        t = say_trim(t);
        std::string text(t);
        if (t.starts_with(':')) {  // (several lines, to a ;)
            text = std::string(t.substr(1));
            while (!say_trim(text).ends_with(';') && k + 1 < p.lines.size()) text += "\n" + std::string(say_trim(p.lines[++k].text));
            if (!say_trim(text).ends_with(';')) return *why = "a ; is wanted at the end of these lines", *at = l.no, false;
            text = std::string(say_trim(text));
            text.pop_back();
        }
        if (const size_t st = text.rfind("<<"); st != std::string::npos && text.ends_with(">>")) text.resize(st);
        if (text.starts_with('"'))  // ("its words" as NAME)
            if (const size_t e = text.find('"', 1); e != std::string::npos) {
                const std::string_view after = say_trim(std::string_view(text).substr(e + 1));
                if (say_starts(after, "as")) it.name = std::string(say_trim(after.substr(2)));
                if (after.empty() || !it.name.empty()) text = text.substr(1, e - 1);
            }
        it.text = puml_text(say_trim(text));
        for (size_t j = items->size(); j-- > 0;)
            if ((*items)[j].level < it.level) {
                it.parent = static_cast<int>(j);
                break;
            }
        items->push_back(std::move(it));
    }
    if (items->empty()) return *why = "nothing in it", *at = 0, false;
    return true;
}

// ---------------------------------------------------------------- Gantt charts

int days_of(int y, int m, int d) {  // (days from 1970-01-01)
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

std::string date_of(int day) {
    const int z = day + 719468, era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const int d = doy - (153 * mp + 2) / 5 + 1, m = mp + (mp < 10 ? 3 : -9), y = yoe + era * 400 + (m <= 2);
    auto two = [](int n) { return (n < 10 ? "0" : "") + std::to_string(n); };
    return std::to_string(y) + "-" + two(m) + "-" + two(d);
}

constexpr std::array<const char*, 7> kDays = {"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"};
constexpr std::array<const char*, 12> kMonths = {"january", "february", "march", "april", "may", "june", "july", "august", "september", "october", "november", "december"};

struct Task {
    std::string name, key;
    u32 line = 0;
    int section = -1;
    bool milestone = false;
    int done = -1;  // (per cent)
    std::optional<int> days;  // (working)
    struct When {
        std::optional<int> day;   // a day,
        int of = -1;              // or a task's
        bool end = true;          // end (else its start),
        int more = 0;             // and so many days after
        bool working = false;
        u32 line = 0;
    };
    std::vector<When> starts, ends;
    std::optional<int> from, to;  // (to: the day after its last)
};

class Gantt {
public:
    explicit Gantt(PumlSource& p) : p_(p), out_(*p.out) {}
    bool read(std::string* why, u32* at);

private:
    bool closed(int day) const {
        if (const auto it = days_.find(day); it != days_.end()) return it->second;
        return week_[static_cast<size_t>(((day + 3) % 7 + 7) % 7)];
    }
    // So many working days on from a day (back, where n < 0).
    int on(int day, int n) const {
        for (int guard = 0; n > 0 && guard < 100000; ++guard) n -= !closed(day++);
        for (int guard = 0; n < 0 && guard < 100000; ++guard) n += !closed(--day);
        return day;
    }
    int open_from(int day) const {
        for (int guard = 0; closed(day) && guard < 1000; ++guard) ++day;
        return day;
    }
    int task(std::string_view name, u32 line) {
        const std::string key = str_lower(say_trim(name));
        if (const auto it = ids_.find(key); it != ids_.end()) return it->second;
        const int k = static_cast<int>(tasks_.size());
        ids_[key] = k;
        Task t;
        t.name = puml_text(say_trim(name)), t.key = key, t.line = line, t.section = section_;
        tasks_.push_back(std::move(t));
        return k;
    }
    bool date(std::string_view* s, int* day) const;
    bool length(std::string_view s, int* days) const;
    bool when(std::string_view s, u32 line, Task::When* w);
    bool says(int t, std::string_view s, u32 line, std::string* why);
    bool solve(std::string* why, u32* at);

    PumlSource& p_;
    SaySource& out_;
    std::vector<Task> tasks_;
    std::map<std::string, int> ids_;
    std::vector<std::string> sections_;
    int section_ = -1;
    std::array<bool, 7> week_{};
    std::map<int, bool> days_;  // (days closed, or opened, on their own)
    int start_ = 0;
    bool dated_ = false;
};

// A number at the front of s.
bool number(std::string_view* s, int* n) {
    size_t i = 0;
    int v = 0;
    while (i < s->size() && i < 7 && std::isdigit(static_cast<unsigned char>((*s)[i]))) v = v * 10 + ((*s)[i++] - '0');
    if (i == 0) return false;
    *n = v, s->remove_prefix(i);
    return true;
}

// 2026-01-31, 2026/01/31, D+4, "the 31st of january 2026", "january 31st 2026".
bool Gantt::date(std::string_view* s, int* day) const {
    std::string_view t = say_trim(*s);
    if (say_starts(t, "the")) t = say_trim(t.substr(3));
    if ((t.starts_with("D+") || t.starts_with("d+"))) {
        t.remove_prefix(2);
        int n = 0;
        if (!number(&t, &n)) return false;
        *day = start_ + n, *s = t;
        return true;
    }
    int y = 0, m = 0, d = 0;
    std::string word;
    auto month = [&](std::string_view* from) {
        const std::string_view after = say_word(*from, &word);
        for (size_t k = 0; k < kMonths.size(); ++k)
            if (word.size() >= 3 && std::string_view(kMonths[k]).starts_with(word)) return m = static_cast<int>(k) + 1, *from = after, true;
        return false;
    };
    auto ordinal = [&](std::string_view* from) {
        if (!number(from, &d)) return false;
        for (const char* e : {"st", "nd", "rd", "th"})
            if (say_starts(*from, e)) return from->remove_prefix(2), true;
        return true;
    };
    if (month(&t)) {
        if (!ordinal(&t)) return false;
        t = say_trim(t);
        if (t.starts_with(',')) t = say_trim(t.substr(1));
        if (!number(&t, &y)) return false;
    } else {
        int first = 0;
        std::string_view u = t;
        if (!number(&u, &first)) return false;
        if (first >= 1000 && (u.starts_with('-') || u.starts_with('/'))) {
            y = first, u.remove_prefix(1);
            if (!number(&u, &m) || (!u.starts_with('-') && !u.starts_with('/'))) return false;
            u.remove_prefix(1);
            if (!number(&u, &d)) return false;
            t = u;
        } else {
            if (!ordinal(&t)) return false;
            t = say_trim(t);
            if (say_starts(t, "of")) t = say_trim(t.substr(2));
            if (!month(&t) || !number(&t, &y)) return false;
        }
    }
    if (y < 1000 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    *day = days_of(y, m, d), *s = t;
    return true;
}

// "5 days", "1 week and 2 days": a week is its open days.
bool Gantt::length(std::string_view s, int* days) const {
    int total = 0;
    s = say_trim(s);
    const int week = std::max<int>(1, static_cast<int>(std::ranges::count(week_, false)));
    while (!s.empty()) {
        int n = 0;
        if (!number(&s, &n)) return false;
        std::string unit;
        s = say_word(s, &unit);
        if (unit == "working" || unit == "calendar") s = say_word(s, &unit);
        if (unit == "day" || unit == "days") total += n;
        else if (unit == "week" || unit == "weeks") total += n * week;
        else if (unit == "month" || unit == "months") total += n * 30;
        else return false;
        if (say_starts(s, "and")) s = say_trim(s.substr(3));
    }
    *days = total;
    return total > 0;
}

// When a task starts or ends: a date, "at [X]'s end", "3 days after [X]'s start".
bool Gantt::when(std::string_view s, u32 line, Task::When* w) {
    s = say_trim(s);
    w->line = line;
    for (const char* lead : {"at", "on", "the"})
        if (say_starts(s, lead)) s = say_trim(s.substr(std::string_view(lead).size()));
    int d = 0;
    std::string_view t = s;
    if (date(&t, &d) && say_trim(t).empty()) return w->day = d, true;
    int sign = 1;
    if (int n = 0; number(&s, &n)) {
        std::string unit;
        s = say_word(s, &unit);
        if (unit == "working") w->working = true, s = say_word(s, &unit);
        if (!unit.starts_with("day") && !unit.starts_with("week")) return false;
        std::string way;
        s = say_word(s, &way);
        if (way == "before") sign = -1;
        else if (way != "after") return false;
        w->more = sign * n * (unit.starts_with("week") ? 7 : 1);
    }
    if (!s.starts_with('[')) return false;
    const size_t e = s.find(']');
    if (e == std::string_view::npos) return false;
    w->of = task(s.substr(1, e - 1), line);
    const std::string side = str_lower(say_trim(s.substr(e + 1)));
    if (side.ends_with("end")) return true;
    w->end = false;
    return side.ends_with("start");
}

// One thing said of a task: "lasts 5 days", "is 40% completed"...
bool Gantt::says(int k, std::string_view s, u32 line, std::string* why) {
    s = say_trim(s);
    std::string verb;
    const std::string_view rest = say_word(s, &verb);
    auto t = [&]() -> Task& { return tasks_[static_cast<size_t>(k)]; };
    if (verb == "lasts" || verb == "requires" || verb == "last" || verb == "require") {
        int d = 0;
        if (!length(rest, &d)) return *why = "a length is wanted (5 days, 2 weeks)", false;
        t().days = d;
        return true;
    }
    if (verb == "starts" || verb == "start" || verb == "ends" || verb == "end" || verb == "happens" || verb == "happen") {
        Task::When w;
        if (!when(rest, line, &w)) return *why = "a date, or a task's start or end, is wanted (2026-01-31, at [Task]'s end)", false;
        if (verb[0] == 'h') t().milestone = true;
        (verb[0] == 'e' ? t().ends : t().starts).push_back(w);
        return true;
    }
    if (verb == "is" || verb == "are") {
        std::string_view r = rest;
        int n = 0;
        if (number(&r, &n) && r.starts_with('%')) return t().done = std::min(n, 100), true;
        if (say_starts(rest, "colored") || say_starts(rest, "coloured")) return out_.left_out(line, "a task's colours are not drawn"), true;
        if (say_starts(rest, "deleted")) return out_.left_out(line, "a deleted task is drawn like the others"), true;
        return *why = "\"is " + std::string(rest.substr(0, 20)) + "\" is not understood", false;
    }
    if (verb == "displays") return out_.left_out(line, "tasks on the same row are drawn a row each"), true;
    if (verb == "links") return out_.left_out(line, "a task's link is not followed"), true;
    if (verb == "pauses" || verb == "pause") return out_.left_out(line, "a pause in a task is not drawn"), true;
    return *why = "\"" + std::string(s.substr(0, 24)) + "\" is not understood (lasts, starts, ends, happens or is)", false;
}

// Each task's days, in as many passes as the tasks they hang on need.
bool Gantt::solve(std::string* why, u32* at) {
    for (bool moved = true; moved;) {
        moved = false;
        for (Task& t : tasks_) {
            if (t.from) continue;
            auto known = [&](const std::vector<Task::When>& ws) {
                return std::ranges::all_of(ws, [&](const Task::When& w) { return w.day || tasks_[static_cast<size_t>(w.of)].from; });
            };
            if (!known(t.starts) || !known(t.ends)) continue;
            auto day = [&](const Task::When& w) {
                if (w.day) return *w.day;
                const Task& o = tasks_[static_cast<size_t>(w.of)];
                const int base = w.end ? *o.to : *o.from;
                return w.working ? on(base, w.more) : base + w.more;
            };
            std::optional<int> from, to;
            for (const Task::When& w : t.starts) from = std::max(from.value_or(INT32_MIN), day(w));
            // (a date it ends at is its last day; a task's end, the day after its last already)
            for (const Task::When& w : t.ends) to = std::max(to.value_or(INT32_MIN), day(w) + (w.day.has_value() || !w.end));
            if (t.milestone) {
                t.from = t.to = from.value_or(to.value_or(start_));
            } else if (to && !from) {
                t.to = to, t.from = on(*to, -t.days.value_or(1));
            } else {
                t.from = open_from(from.value_or(start_));
                t.to = to ? std::max(*to, *t.from + 1) : on(*t.from, t.days.value_or(1));
            }
            moved = true;
        }
    }
    for (const Task& t : tasks_)
        if (!t.from) return *why = "[" + t.name + "] waits for itself", *at = t.starts.empty() ? t.line : t.starts.front().line, false;
    return true;
}

bool Gantt::read(std::string* why, u32* at) {
    int last = -1;
    start_ = days_of(2001, 1, 1);  // (without a date: its days counted from a year's first)
    // The project's start first: D+3 counts from it, wherever it is.
    auto start_line = [&](std::string_view s) {
        if (!say_starts(s, "project")) return false;
        s = say_trim(s.substr(7));
        if (!say_starts(s, "starts")) return false;
        s = say_trim(s.substr(6));
        if (say_starts(s, "on")) s = say_trim(s.substr(2));
        int d = 0;
        if (!date(&s, &d)) return false;
        start_ = d, dated_ = true;
        return true;
    };
    for (const SayLine& l : p_.lines) start_line(say_trim(l.text));
    for (size_t k = 0; k < p_.lines.size(); ++k) {
        const u32 no = p_.lines[k].no;
        std::string_view s = say_trim(p_.lines[k].text);
        auto fail = [&](const std::string& w) { return *why = w, *at = no, false; };
        if (say_starts(s, "the") && say_starts(say_trim(s.substr(3)), "project")) s = say_trim(s.substr(3));
        if (start_line(s)) continue;
        std::string word;
        const std::string_view rest = say_word(s, &word);
        if (s.starts_with("--")) {  // -- a section --
            while (s.starts_with('-')) s.remove_prefix(1);
            while (s.ends_with('-')) s.remove_suffix(1);
            section_ = static_cast<int>(sections_.size());
            sections_.push_back(puml_text(say_trim(s)));
            continue;
        }
        if (word == "note") {
            out_.left_out(no, "a task's note is not drawn");
            if (puml_colon(s) == std::string_view::npos) puml_block(p_.lines, &k, "end note");
            continue;
        }
        const bool then = word == "then";
        if (then) s = rest;
        if (s.starts_with('[')) {
            const size_t e = s.find(']');
            if (e == std::string_view::npos) return fail("a ] is wanted after the task's name");
            const int t = task(s.substr(1, e - 1), no);
            std::string_view more = say_trim(s.substr(e + 1));
            PumlArrow a;
            if (puml_arrow(more, &a) && a.from == 0) {  // [A] -> [B]
                const std::string_view to = say_trim(more.substr(a.to));
                if (!to.starts_with('[') || to.find(']') == std::string_view::npos) return fail("a task is wanted at the arrow's end");
                Task::When w;
                w.of = t, w.line = no;
                const int other = task(to.substr(1, to.find(']') - 1), no);
                tasks_[static_cast<size_t>(other)].starts.push_back(w);
                last = other;
                continue;
            }
            if (then && last >= 0) {
                Task::When w;
                w.of = last, w.line = no;
                tasks_[static_cast<size_t>(t)].starts.push_back(w);
            }
            last = t;
            if (say_starts(more, "as")) {
                more = say_trim(more.substr(2));
                const size_t end = more.find(']');
                if (!more.starts_with('[') || end == std::string_view::npos) return fail("a short name is wanted: [Task] as [T]");
                ids_[str_lower(say_trim(more.substr(1, end - 1)))] = t;
                more = say_trim(more.substr(end + 1));
            }
            if (say_starts(more, "on") && say_trim(more.substr(2)).starts_with('{')) {  // on {Alice} {Bob:50%}
                out_.left_out(no, "who does a task is not drawn");
                more = say_trim(more.substr(2));
                while (more.starts_with('{') && more.find('}') != std::string_view::npos) more = say_trim(more.substr(more.find('}') + 1));
            }
            // What it is said to do, one after the other: "starts ... and lasts ...".
            std::string low = str_lower(more);
            size_t from = 0;
            while (from < more.size()) {
                size_t to = more.size(), next = to;
                for (const char* v : {" and is ", " and lasts ", " and requires ", " and starts ", " and ends ", " and happens ", " and displays ", " and links ", " and pauses "})
                    if (const size_t p = low.find(v, from); p < to) to = p, next = p + 5;
                std::string w;
                if (!says(t, more.substr(from, to - from), no, &w)) return fail(w);
                from = next;
            }
            continue;
        }
        const std::string low = str_lower(s);
        // Days closed and opened: "saturday are closed", "2026-01-01 to 2026-01-05 is closed".
        const bool shut = low.ends_with(" closed"), open = low.ends_with(" open") || low.ends_with(" opened");
        if (shut || open) {
            bool day = false;
            for (size_t w = 0; w < kDays.size(); ++w)
                if (word.starts_with(kDays[w])) week_[w] = shut, day = true;
            if (word == "weekends" || word == "weekend") week_[5] = week_[6] = shut, day = true;
            if (day) continue;
            std::string_view t = s;
            int a = 0, b = 0;
            if (!date(&t, &a)) return fail("a day is wanted before " + std::string(shut ? "closed" : "open"));
            b = a, t = say_trim(t);
            if (say_starts(t, "to")) {
                t = say_trim(t.substr(2));
                if (!date(&t, &b)) return fail("a date is wanted after to");
            }
            for (int d = a; d <= b && d < a + 4000; ++d) days_[d] = shut;
            continue;
        }
        if (word == "printscale" || word == "projectscale" || word == "ganttscale") {
            out_.left_out(no, word + " is not followed (the scale fits the room)");
            continue;
        }
        if (word == "today" || word == "language" || word == "separator" || word == "resource" || s.starts_with('{') || low.find(" colored ") != std::string::npos || low.find(" named ") != std::string::npos) {
            out_.left_out(no, word == "today" ? "today's colour is not drawn" : word == "language" ? "language is not followed" : word == "separator" ? "a separator is not drawn" : s.starts_with('{') || word == "resource" ? "who does a task is not drawn" : "colours and names of days are not drawn");
            continue;
        }
        return fail("a task is wanted ([Task] lasts 5 days): \"" + std::string(s.substr(0, 24)) + "\"");
    }
    if (tasks_.empty()) return *why = "no tasks in it", *at = 0, false;
    if (std::ranges::count(week_, false) == 0) return *why = "every day of the week is closed", *at = 0, false;
    if (!solve(why, at)) return false;
    out_.add("dateFormat YYYY-MM-DD", 1);
    if (!dated_ && std::ranges::none_of(tasks_, [&](const Task& t) { return std::ranges::any_of(t.starts, [&](const Task::When& w) { return w.day && std::abs(*w.day - start_) > 3000; }); })) out_.add("axisFormat day %-j", 1);
    std::string shut;
    for (size_t w = 0; w < kDays.size(); ++w)
        if (week_[w]) shut += (shut.empty() ? "" : ", ") + std::string(kDays[w]);
    for (const auto& [d, c] : days_)
        if (c) shut += (shut.empty() ? "" : ", ") + date_of(d);
    if (!shut.empty()) out_.add("excludes " + shut, 1);
    std::string opened;
    for (const auto& [d, c] : days_)
        if (!c) opened += (opened.empty() ? "" : ", ") + date_of(d);
    if (!opened.empty()) out_.add("includes " + opened, 1);
    int section = -1;
    for (size_t k = 0; k < tasks_.size(); ++k) {
        const Task& t = tasks_[k];
        if (t.section != section) out_.add("section " + say_bare(sections_[static_cast<size_t>(t.section)]), t.line), section = t.section;
        std::string name;
        for (const char c : say_bare(t.name + (t.done > 0 && t.done < 100 ? " (" + std::to_string(t.done) + "%)" : ""))) name += c == ':' ? "#58;" : std::string(1, c);
        // (its first letter by number: a task may be called "Title page" or "Section 2")
        if (std::isalpha(static_cast<unsigned char>(name[0]))) name = "#" + std::to_string(static_cast<int>(name[0])) + ";" + name.substr(1);
        const std::string id = "t" + std::to_string(k);
        out_.add(name + " :" + (t.milestone ? "milestone, " : t.done == 100 ? "done, " : t.done > 0 ? "active, " : "") + id + ", " + date_of(*t.from) + ", " + (t.milestone ? "0d" : date_of(*t.to)), t.line);
        out_.node(id, t.name + " \xC2\xB7 " + date_of(*t.from) + (*t.to > *t.from + 1 ? " to " + date_of(*t.to - 1) : ""), t.line);
    }
    return true;
}

}  // namespace

bool puml_mindmap(PumlSource& p, std::string* why, u32* at) {
    std::vector<Item> items;
    const bool ok = items_of(p, &items, why, at, [&](std::string_view s, u32) { return str_lower(s) == "left side" || str_lower(s) == "right side"; });
    if (!ok) return false;
    bool second = false;
    for (size_t k = 0; k < items.size(); ++k) {
        const Item& it = items[k];
        if (it.parent < 0 && k > 0) {
            second = true;
            p.out->left_out(it.line, "a second root, with what is under it, is not drawn (one to a mindmap)");
        } else if (it.parent >= 0) {
            second = false;
            for (int a = it.parent; a >= 0; a = items[static_cast<size_t>(a)].parent) second = second || (a > 0 && items[static_cast<size_t>(a)].parent < 0);
        }
        if (second) continue;
        int depth = 0;
        for (int a = it.parent; a >= 0; a = items[static_cast<size_t>(a)].parent) ++depth;
        if (!it.css.empty()) p.out->left_out(it.line, "an item's colour is not drawn");
        const std::string id = "n" + std::to_string(k), text = say_quoted(it.text);
        p.out->add(std::string(static_cast<size_t>(depth) * 2, ' ') + id + (it.boxless ? "[" + text + "]" : "(" + text + ")"), it.line);
        p.out->node(id, it.text, it.line);
    }
    return true;
}

bool puml_wbs(PumlSource& p, std::string* why, u32* at) {
    std::vector<Item> items;
    struct Tie {
        std::string from, to;
        char way;
        u32 line;
    };
    std::vector<Tie> ties;
    const bool ok = items_of(p, &items, why, at, [&](std::string_view s, u32 line) {
        PumlArrow a;
        if (!puml_arrow(s, &a)) return false;
        ties.push_back({std::string(say_trim(s.substr(0, a.from))), std::string(say_trim(s.substr(a.to))), a.left == "<" ? '<' : '>', line});
        return true;
    });
    if (!ok) return false;
    SayFlow flow;
    for (size_t k = 0; k < items.size(); ++k) {
        const Item& it = items[k];
        const int n = flow.node(it.name.empty() ? "\x01" + std::to_string(k) : it.name, it.line);
        SayFlow::Node& nd = flow.nodes[static_cast<size_t>(n)];
        if (static_cast<size_t>(n) != k) return *why = "two items are called " + it.name, *at = it.line, false;
        nd.label = it.text, nd.css = it.css, nd.shape = it.boxless ? "text" : "rect";
        if (it.parent < 0) continue;
        SayFlow::Edge e;
        e.from = it.parent, e.to = n, e.head_to = "none", e.at = it.line;
        flow.edge(std::move(e));
    }
    for (const Tie& t : ties) {
        const int a = flow.find(t.from), b = flow.find(t.to);
        if (a < 0 || b < 0) return *why = "no item is called " + (a < 0 ? t.from : t.to), *at = t.line, false;
        SayFlow::Edge e;
        e.from = a, e.to = b, e.line = '.', e.at = t.line;
        if (t.way == '<') std::swap(e.from, e.to);
        flow.edge(std::move(e));
    }
    flow.write(p.out);
    return true;
}

bool puml_gantt(PumlSource& p, std::string* why, u32* at) { return Gantt(p).read(why, at); }

}  // namespace blit

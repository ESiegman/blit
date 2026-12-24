// What waits for what, the Tasks tab's rows, and a task ticked in its note
// (notetasks.hpp).
#include "notetasks.hpp"

#include <algorithm>
#include <map>
#include <tuple>

#include "noterepeat.hpp"
#include "notetemplate.hpp"
#include "strutil.hpp"

namespace blit {

NoteDue note_due(std::string_view due, std::string_view today) {  // (days compare as text)
    if (due.empty()) return NoteDue::kNone;
    if (due <= today) return due == today ? NoteDue::kToday : NoteDue::kOverdue;
    return due <= note_day_plus(today, 7) ? NoteDue::kWeek : NoteDue::kLater;
}

const char* note_due_name(NoteDue due) {
    switch (due) {
        case NoteDue::kOverdue: return "Overdue";
        case NoteDue::kToday: return "Today";
        case NoteDue::kWeek: return "Next 7 days";
        case NoteDue::kLater: return "Later";
        case NoteDue::kNone: break;
    }
    return "No due date";
}

std::string note_day_text(std::string_view day, std::string_view today) {
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (!note_date(day)) return {};
    const std::string_view year = day.substr(0, 4);
    return std::string(kMonths[(day[5] - '0') * 10 + day[6] - '0' - 1]) + " " + std::string(day.substr(day[8] == '0' ? 9 : 8)) + (today.starts_with(year) ? "" : " " + std::string(year));
}

std::string note_effort_text(u32 minutes) {
    const u32 h = minutes / 60, m = minutes % 60;
    return (h ? std::to_string(h) + "h" : std::string()) + (h && m ? " " : "") + (m || !h ? std::to_string(m) + "m" : std::string());
}

u32 note_streak(const NoteTask& task, std::string_view today) { return task.streak < 0 || (!task.due.empty() && task.due < today) ? 0 : static_cast<u32>(task.streak); }

std::vector<NoteTodo> note_todos(std::vector<NoteTaskIn> tasks, std::string_view today, const NoteFolders& folders) {
    std::vector<NoteTodo> out;
    out.reserve(tasks.size());
    std::map<std::pair<size_t, std::string>, std::vector<size_t>> named;  // (by the folder they are in, and the id)
    for (NoteTaskIn& t : tasks) {
        if (!t.task.id.empty()) named[{folders.of(t.path), str_lower(t.task.id)}].push_back(out.size());
        out.push_back({std::move(t.path), std::move(t.task), NoteTodo::kReady, {}, {}});
    }
    const auto finished = [&](const NoteTask& t) { return t.done || (!t.repeat.empty() && !t.last.empty() && t.due > today); };
    std::vector<std::vector<size_t>> needs(out.size()), needed(out.size());  // (what is still to be done)
    for (size_t i = 0; i < out.size(); ++i) {
        NoteTodo& t = out[i];
        if (t.task.done) continue;
        for (const std::string& id : t.task.needs) {
            const auto it = named.find({folders.of(t.path), str_lower(id)});
            if (it == named.end()) {
                t.why += (t.why.empty() ? "No task has id:" : ", nor id:") + id;
                continue;
            }
            const bool here = std::ranges::any_of(it->second, [&](size_t j) { return out[j].path == t.path; });
            for (const size_t j : it->second)
                if ((!here || out[j].path == t.path) && !finished(out[j].task) && !std::ranges::contains(needs[i], j)) needs[i].push_back(j), needed[j].push_back(i);
        }
    }
    // What is left once every task that needs nothing left is taken away,
    // over and over, is in a loop, or needs one that is.
    std::vector<size_t> count(out.size()), free;
    std::vector<bool> left(out.size(), true);
    for (size_t i = 0; i < out.size(); ++i)
        if (count[i] = needs[i].size(); !count[i]) free.push_back(i);
    while (!free.empty()) {
        const size_t j = free.back();
        free.pop_back();
        left[j] = false;
        for (const size_t i : needed[j])
            if (--count[i] == 0) free.push_back(i);
    }
    // The shortest way round from one back to itself ({}: there is none).
    std::vector<size_t> from(out.size()), seen(out.size(), out.size());
    const auto loop = [&](size_t start) {
        std::vector<size_t> next{start};
        for (size_t k = 0; k < next.size(); ++k)
            for (const size_t j : needs[next[k]]) {
                if (j == start) {
                    std::vector<size_t> way{start};
                    for (size_t i = next[k]; i != start; i = from[i]) way.push_back(i);
                    way.push_back(start);
                    std::ranges::reverse(way);
                    return way;
                }
                if (!left[j] || seen[j] == start) continue;
                seen[j] = start;
                from[j] = next[k];
                next.push_back(j);
            }
        return std::vector<size_t>();
    };
    for (size_t i = 0; i < out.size(); ++i) {
        if (needs[i].empty()) continue;
        NoteTodo& t = out[i];
        std::string why;
        if (const std::vector<size_t> way = left[i] ? loop(i) : std::vector<size_t>(); !way.empty()) {
            t.wait = NoteTodo::kLoop;
            for (const size_t j : way) why += (why.empty() ? "In a loop: " : " needs ") + out[j].task.id;
        } else {
            t.wait = NoteTodo::kWaits;
            for (const size_t j : needs[i]) why += (why.empty() ? "Waits for: " : ", ") + (out[j].task.text.empty() ? out[j].task.id : out[j].task.text);
        }
        t.why = why + (t.why.empty() ? "" : ". ") + t.why;
    }
    return out;
}

void note_todos_sort(std::vector<NoteTodo>* tasks, NoteGroup by) {
    std::ranges::stable_sort(*tasks, [by](const NoteTodo& a, const NoteTodo& b) {
        const auto rank = [by](const NoteTodo& t) { return by == NoteGroup::kNote && t.wait == NoteTodo::kWaits ? NoteTodo::kReady : t.wait; };
        const auto ra = rank(a), rb = rank(b);
        if (by == NoteGroup::kNote && ra == NoteTodo::kReady && rb == ra) return std::tie(a.path, a.task.line) < std::tie(b.path, b.task.line);
        const bool never_a = a.task.due.empty(), never_b = b.task.due.empty();
        return std::tie(ra, never_a, a.task.due, a.path, a.task.line) < std::tie(rb, never_b, b.task.due, b.path, b.task.line);
    });
}

std::vector<NoteTaskLine> note_task_lines(const std::vector<NoteTodo>& tasks, std::string_view today, NoteGroup by, bool waiting, const NoteFolders& folders) {
    std::vector<NoteTaskLine> out;
    size_t heading = 0;
    for (size_t i = 0; i < tasks.size(); ++i) {
        const NoteTodo& t = tasks[i];
        if (t.wait == NoteTodo::kWaits && !waiting) continue;
        const NoteDue due = note_due(t.task.due, today);
        NoteTaskLine h;
        h.heading = true;
        h.task = i;
        if (t.wait == NoteTodo::kLoop) {
            h.name = "In a loop";
            h.wrong = true;
        } else if (by == NoteGroup::kNote) {
            h.name = folders.shown(t.path);
        } else if (t.wait == NoteTodo::kWaits) {
            h.name = "Waiting";
        } else {
            h.late = due == NoteDue::kOverdue;
            h.name = by == NoteGroup::kDue || (due != NoteDue::kWeek && due != NoteDue::kLater) ? note_due_name(due) : note_weekday(t.task.due).substr(0, 3) + " " + note_day_text(t.task.due, today);
        }
        if (out.empty() || out[heading].name != h.name || out[heading].wrong != h.wrong) {
            heading = out.size();
            out.push_back(std::move(h));
        }
        if (!t.task.done) {
            ++out[heading].open;
            out[heading].effort += t.task.effort;
        }
        NoteTaskLine l;
        l.late = due == NoteDue::kOverdue;
        l.task = i;
        out.push_back(std::move(l));
    }
    return out;
}

namespace {

const NoteTask* same_task(const Note& note, const NoteTask& was) {
    const NoteTask* best = nullptr;
    auto away = [&](const NoteTask& t) { return t.line > was.line ? t.line - was.line : was.line - t.line; };
    for (const NoteTask& t : note.tasks)
        if (t.done == was.done && t.text == was.text && t.due == was.due && (!best || away(t) < away(*best))) best = &t;
    return best;
}

// Its line from between its brackets on, with its next day, and today as the day it was done, in it.
std::string moved_on(std::string_view text, const NoteTask& t, const NoteNext& next, std::string_view today, i32 streak) {
    std::string out(text.substr(t.mark, t.end - t.mark));
    bool due = false, last = false;
    for (size_t i = t.words.size(); i-- > 0;) {
        const NoteTaskWord& w = t.words[i];
        std::string put;
        if (w.kind == NoteTaskWord::kDue) put = "due:" + next.day, due = true;
        else if (w.kind == NoteTaskWord::kLast) put = "done:" + std::string(today), last = true;
        else if (w.kind == NoteTaskWord::kStreak) put = "streak:" + std::to_string(streak);
        else if (w.kind == NoteTaskWord::kAt) {  // (as long before the day it is due as it was)
            NoteAt at = note_at(t.at).value_or(NoteAt{});
            if (at.day.empty()) continue;
            at.day = t.due.empty() ? next.day : note_day_plus(at.day, note_days_between(t.due, next.day));
            put = "at:" + note_at_text(at);
        } else if (w.kind == NoteTaskWord::kRepeat && next.on) put = t.repeat + "@" + std::to_string(next.on);
        else continue;
        out.replace(w.from - t.mark, w.to - w.from, put);
    }
    if (!due) out += " due:" + next.day;
    if (!last) out += " done:" + std::string(today);
    return out;
}

}  // namespace

std::optional<NoteTick> note_task_tick(std::string_view text, const NoteTask& was, std::string_view today) {
    const Note note = note_read(text);
    const NoteTask* const t = same_task(note, was);
    if (!t) return std::nullopt;
    NoteTick out{t->mark, t->mark + 1, was.done ? " " : "x", std::string(text.substr(t->mark, 1)), t->line, {}, -1};
    const std::optional<NoteRepeat> rule = was.done ? std::nullopt : note_repeat(t->repeat);
    // (With no day it is due, from the one it was to be done.)
    const NoteNext next = rule ? note_repeat_next(*rule, t->due.empty() ? note_at(t->at).value_or(NoteAt{}).day : t->due, today) : NoteNext();
    if (next.day.empty()) return out;
    constexpr i32 kMost = 999999;  // (six digits: what is read)
    if (t->streak >= 0) out.streak = std::min(static_cast<i32>(note_streak(*t, today)) + 1, kMost);
    out.to = t->end;
    out.was = text.substr(t->mark, t->end - t->mark);
    out.put = moved_on(text, *t, next, today, out.streak);
    out.again = next.day;
    return out;
}

std::optional<NoteTask> note_task_find(std::string_view text, const NoteTask& was) {
    const Note note = note_read(text);
    const NoteTask* const t = same_task(note, was);
    return t ? std::optional(*t) : std::nullopt;
}

std::optional<NoteTask> note_task_on(std::string_view text, u32 line) {
    Note note = note_read(text);
    for (NoteTask& t : note.tasks)
        if (t.line == line) return std::move(t);
    return std::nullopt;
}

std::optional<NoteTick> note_task_back(std::string_view text, const NoteTask& now, const NoteTick& tick) {
    const Note note = note_read(text);
    const NoteTask* const t = same_task(note, now);
    if (!t || text.substr(t->mark, t->end - t->mark) != tick.put) return std::nullopt;
    return NoteTick{t->mark, t->end, tick.was, tick.put, t->line, {}, -1};
}

}  // namespace blit

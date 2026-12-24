// The time grid's blocks, and a task moved on it (noteplan.hpp).
#include "noteplan.hpp"

#include <algorithm>
#include <tuple>

#include "notetemplate.hpp"

namespace blit {

NoteAt note_when(const NoteTask& task) {
    NoteAt at = note_at(task.at).value_or(NoteAt{});
    if (at.day.empty()) at.day = task.due;
    if (at.day.empty()) at.minute = -1;
    return at;
}

i32 note_plan_length(const NoteTask& task) {
    const i32 left = kPlanDay - std::max(note_when(task).minute, 0);
    return std::min(task.effort ? static_cast<i32>(std::min<u32>(task.effort, kPlanDay)) : kPlanLength, left);
}

std::string note_week_start(std::string_view day) {
    static constexpr std::string_view kDays[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
    const auto* const at = std::ranges::find(kDays, note_weekday(day));
    return at == std::end(kDays) ? std::string(day) : note_day_plus(day, -static_cast<int>(at - std::begin(kDays)));
}

NotePlan note_plan(const std::vector<NoteTodo>& tasks, std::string_view first, u32 days, std::string_view today, bool done) {
    NotePlan out;
    for (size_t i = 0; i < tasks.size(); ++i) {
        const NoteTodo& t = tasks[i];
        if (t.task.done && !done) continue;
        const NoteAt at = note_when(t.task);
        const int day = note_days_between(first, at.day);
        if (at.day.empty() || day < 0 || day >= static_cast<int>(days)) {
            if (!t.task.done && t.wait != NoteTodo::kWaits && at.day < today) out.rest.push_back(i);  // ("" is before every day)
            continue;
        }
        NotePlanBlock b;
        b.task = i;
        b.day = static_cast<u32>(day);
        if (at.minute >= 0) b.from = at.minute, b.to = at.minute + note_plan_length(t.task);
        out.blocks.push_back(b);
    }
    std::ranges::stable_sort(out.rest, [&](size_t a, size_t b) {
        const std::string da = note_when(tasks[a].task).day, db = note_when(tasks[b].task).day;
        return std::tuple(da.empty(), da) < std::tuple(db.empty(), db);
    });
    std::ranges::stable_sort(out.blocks, [](const NotePlanBlock& a, const NotePlanBlock& b) { return std::tuple(a.day, a.from, -a.to) < std::tuple(b.day, b.from, -b.to); });
    // Those that overlap, one through another, share the day's width: each
    // in the first column free at its start. (A short one is drawn as long as
    // one that does not say, so that its name can be read.)
    const auto end = [](const NotePlanBlock& b) { return std::max(b.to, b.from + kPlanLength); };
    for (size_t i = 0; i < out.blocks.size();) {
        if (out.blocks[i].from < 0) {
            ++i;
            continue;
        }
        std::vector<i32> lanes;  // (where each column is free from)
        i32 until = end(out.blocks[i]);
        size_t k = i;
        for (; k < out.blocks.size() && out.blocks[k].day == out.blocks[i].day && (k == i || out.blocks[k].from < until); ++k) {
            NotePlanBlock& b = out.blocks[k];
            const auto free = std::ranges::find_if(lanes, [&](i32 at) { return at <= b.from; });
            b.lane = static_cast<u32>(free - lanes.begin());
            if (free == lanes.end()) lanes.push_back(end(b));
            else *free = end(b);
            until = std::max(until, end(b));
        }
        for (; i < k; ++i) out.blocks[i].lanes = static_cast<u32>(lanes.size());
    }
    return out;
}

i32 note_plan_free(const NotePlan& plan, u32 day, i32 from, i32 length, size_t but) {
    i32 at = (std::max(from, 0) + kPlanStep - 1) / kPlanStep * kPlanStep;
    for (const NotePlanBlock& b : plan.blocks)  // (as they start)
        if (b.day == day && b.from >= 0 && b.task != but && b.to > at && b.from < at + length) at = (b.to + kPlanStep - 1) / kPlanStep * kPlanStep;
    return at + length <= kPlanDay ? at : -1;
}

std::optional<NotePut> note_plan_put(std::string_view text, const NoteTask& was, const std::optional<NoteAt>& at, std::optional<u32> effort) {
    const std::optional<NoteTask> t = note_task_find(text, was);
    if (!t) return std::nullopt;
    std::string out(text.substr(t->mark, t->end - t->mark));
    const std::string before = out;
    // A word of the line put another way, taken out ("") or added at its end.
    const auto say = [&](NoteTaskWord::Kind kind, const std::string& put) {
        const auto w = std::ranges::find(t->words, kind, &NoteTaskWord::kind);
        if (w == t->words.end()) return put.empty() ? out : out + (out.ends_with(' ') ? "" : " ") + put;
        size_t from = w->from - t->mark, to = w->to - t->mark;
        if (put.empty())
            while (from > 2 && (out[from - 1] == ' ' || out[from - 1] == '\t')) --from;  // (and the space before it)
        return out.substr(0, from) + put + out.substr(to);
    };
    std::string when, long_;
    if (at && !at->day.empty()) {
        NoteAt said = *at;
        if (said.day == t->due) said.day.clear();
        when = note_at_text(said);
        if (!when.empty()) when = "at:" + when;
    }
    if (effort && *effort) {
        long_ = "effort:";
        for (const char c : note_effort_text(*effort))
            if (c != ' ') long_ += c;
    }
    // (The one further on first: the places before it stay as they are.)
    struct Say {
        NoteTaskWord::Kind kind;
        const std::string* put;
        u32 place;
    };
    std::vector<Say> says;
    const auto place = [&](NoteTaskWord::Kind kind) {
        const auto w = std::ranges::find(t->words, kind, &NoteTaskWord::kind);
        return w == t->words.end() ? 0u : w->from;  // (one that is added: last)
    };
    if (at) says.push_back({NoteTaskWord::kAt, &when, place(NoteTaskWord::kAt)});
    if (effort) says.push_back({NoteTaskWord::kEffort, &long_, place(NoteTaskWord::kEffort)});
    std::ranges::stable_sort(says, std::ranges::greater{}, &Say::place);
    for (const Say& s : says) out = say(s.kind, *s.put);
    if (out == before) return std::nullopt;
    return NotePut{t->mark, t->end, std::move(out), t->line};
}

std::string note_time_text(i32 from, i32 to) {
    if (from < 0) return {};
    const auto one = [](i32 m) { return note_at_text({{}, m}); };
    return one(from) + (to < 0 ? "" : " to " + (to >= kPlanDay ? std::string("24:00") : one(to)));
}

std::string note_when_text(const NoteTask& task, std::string_view today) {
    const NoteAt at = note_when(task);
    if (at.day.empty()) return {};
    return note_weekday(at.day).substr(0, 3) + " " + note_day_text(at.day, today) + (at.minute < 0 ? "" : ", " + note_time_text(at.minute, at.minute + note_plan_length(task)));
}

}  // namespace blit

// The Tasks tab's rows, and a task ticked in its note (notetasks.hpp).
#include "notetasks.hpp"

#include <algorithm>
#include <tuple>

#include "notetemplate.hpp"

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

void note_tasks_sort(std::vector<NoteTaskIn>* tasks) {
    std::ranges::stable_sort(*tasks, [](const NoteTaskIn& a, const NoteTaskIn& b) {
        const bool never_a = a.task.due.empty(), never_b = b.task.due.empty();
        return std::tie(never_a, a.task.due, a.path, a.task.line) < std::tie(never_b, b.task.due, b.path, b.task.line);
    });
}

std::vector<NoteTaskLine> note_task_lines(const std::vector<NoteTaskIn>& tasks, std::string_view today) {
    std::vector<NoteTaskLine> out;
    size_t heading = 0;
    for (size_t i = 0; i < tasks.size(); ++i) {
        const NoteDue due = note_due(tasks[i].task.due, today);
        if (out.empty() || out[heading].due != due) {
            heading = out.size();
            out.push_back({due, true, 0, i});
        }
        out[heading].open += !tasks[i].task.done;
        out.push_back({due, false, 0, i});
    }
    return out;
}

std::optional<NoteTick> note_task_tick(std::string_view text, const NoteTask& was) {
    const Note note = note_read(text);
    const NoteTask* best = nullptr;
    auto away = [&](const NoteTask& t) { return t.line > was.line ? t.line - was.line : was.line - t.line; };
    for (const NoteTask& t : note.tasks)
        if (t.done == was.done && t.text == was.text && t.due == was.due && (!best || away(t) < away(*best))) best = &t;
    if (!best) return std::nullopt;
    return NoteTick{best->mark, was.done ? ' ' : 'x'};
}

}  // namespace blit

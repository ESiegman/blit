#pragma once
// The Tasks tab's rows: every task of the notes under when it is due, what
// is overdue first; and a task ticked where it is written: the one byte of
// its note's text that changes, found again in the text as it is now.
// Pure functions: appnotetasks.cpp draws the rows and writes the note.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notesdb.hpp"

namespace blit {

enum class NoteDue : u8 { kOverdue, kToday, kWeek, kLater, kNone };  // (kWeek: in the next 7 days)
NoteDue note_due(std::string_view due, std::string_view today);
const char* note_due_name(NoteDue due);  // "Overdue", "Today", "Next 7 days", "Later", "No due date"

// Tasks put in the order the tab has them: by due day (none: last), then
// by their note and their place in it.
void note_tasks_sort(std::vector<NoteTaskIn>* tasks);

// A row: a heading over the tasks due then, with how many of them are open,
// or a task (its place in the list).
struct NoteTaskLine {
    NoteDue due = NoteDue::kNone;
    bool heading = false;
    u32 open = 0;   // (a heading's)
    size_t task = 0;
};
// The rows of tasks in the tab's order.
std::vector<NoteTaskLine> note_task_lines(const std::vector<NoteTaskIn>& tasks, std::string_view today);

// A task ticked, or its tick taken away: the byte to change and what to.
struct NoteTick {
    u32 at = 0;
    char to = 'x';
};
// The change that ticks `was` (or unticks it, if it was done) in its note's
// text as it is now, which may have changed since `was` was read: the same
// task, the nearest to where it was. None: it is not there any more, or is
// already so.
std::optional<NoteTick> note_task_tick(std::string_view text, const NoteTask& was);

}  // namespace blit

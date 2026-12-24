#pragma once
// The notes' tasks as a list to work from: those that wait for another left
// out until it is done, and a loop of them found; under when they are due,
// a heading a day, or by note, with their efforts added up; and a task
// ticked where it is written, one that repeats moved on to its next day.
// Pure functions: appnotetasks.cpp draws the rows and writes the note.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notefolders.hpp"
#include "notesdb.hpp"

namespace blit {

enum class NoteDue : u8 { kOverdue, kToday, kWeek, kLater, kNone };  // (kWeek: in the next 7 days)
NoteDue note_due(std::string_view due, std::string_view today);
const char* note_due_name(NoteDue due);  // "Overdue", "Today", "Next 7 days", "Later", "No due date"
// A day as a row has it, with no year where it is this one: "Dec 1", "Jan 20 2027".
std::string note_day_text(std::string_view day, std::string_view today);
// Minutes: "45m", "2h", "1h 30m".
std::string note_effort_text(u32 minutes);
// How many times in a row a habit has been done: none, once a day of it has passed with it not done.
u32 note_streak(const NoteTask& task, std::string_view today);

// A task and whether it can be done yet.
struct NoteTodo {
    enum Wait : u8 {
        kLoop,   // it needs one that needs it, itself or through others: none of them can come first
        kReady,
        kWaits,  // one it needs is still to be done
    };
    std::string path;
    NoteTask task;
    Wait wait = kReady;
    std::string why;    // what it waits for, the loop it is in, an id it needs that no task has ("" none of these)
    std::string again;  // (one that repeats, ticked in the tab: the day it comes back)
};
// Every task with what it needs looked up: an id in its own note first,
// else in all of them (all that have it are then to be done), of the folder
// it is in where there are several. One that repeats counts as done from the
// day it is until it is due again.
std::vector<NoteTodo> note_todos(std::vector<NoteTaskIn> tasks, std::string_view today, const NoteFolders& folders = {});

enum class NoteGroup : u8 { kDue, kDay, kNote };
// Tasks put in the order the tab has them: a loop's first, those that wait
// last (by note: among the others); by due day (none: last), then by their
// note and their place in it.
void note_todos_sort(std::vector<NoteTodo>* tasks, NoteGroup by);

// A row: a heading over some tasks, with how many of them are open and the
// effort those add up to, or a task (its place in the list).
struct NoteTaskLine {
    std::string name;  // a heading's
    bool heading = false;
    bool late = false;   // what is under it is overdue
    bool wrong = false;  // it is a loop's
    u32 open = 0, effort = 0;
    size_t task = 0;
};
// The rows of tasks in the tab's order; those that wait only if `waiting`.
std::vector<NoteTaskLine> note_task_lines(const std::vector<NoteTodo>& tasks, std::string_view today, NoteGroup by, bool waiting, const NoteFolders& folders = {});

// A task ticked, or its tick taken away: the bytes to change and what to.
struct NoteTick {
    u32 from = 0, to = 0;
    std::string put, was;  // (was: what [from, to) says now)
    u32 line = 0;
    std::string again;     // the day it is due again: it is not ticked, but moved on to it ("" it does not repeat)
    i32 streak = -1;       // a habit's, with this time
};
// The change that ticks `was` (or unticks it, if it was done) in its note's
// text as it is now, which may have changed since `was` was read: the same
// task, the nearest to where it was. One that repeats has its next day put
// in it, today as the day it was done, and its streak counted. None: it is
// not there any more, or is already so.
std::optional<NoteTick> note_task_tick(std::string_view text, const NoteTask& was, std::string_view today);
// A task of a text as it says now: the same one, the nearest to where `was` was.
std::optional<NoteTask> note_task_find(std::string_view text, const NoteTask& was);
// The task on a line of a text (from 0), if there is one.
std::optional<NoteTask> note_task_on(std::string_view text, u32 line);
// One that was moved on put back as it was: `now` is the task as it says
// since, `tick` what was done to it.
std::optional<NoteTick> note_task_back(std::string_view text, const NoteTask& now, const NoteTick& tick);

}  // namespace blit

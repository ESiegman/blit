#pragma once
// The notes' tasks on a grid of days and hours: when each is to be worked on
// (its at:, else the day it is due), the blocks a day or a week of them
// makes, those at one time side by side, and those with no day of their own
// yet; and a task given another time or length where it is written. Pure
// functions: appnoteplan.cpp draws the grid and writes the notes.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notetasks.hpp"

namespace blit {

inline constexpr i32 kPlanDay = 24 * 60;   // (minutes)
inline constexpr i32 kPlanStep = 15;       // what a time and a length are moved by
inline constexpr i32 kPlanLength = 30;     // the length drawn for a task that does not say its effort

// The day and the minute of it a task is at ("" none; -1: at no time of it).
NoteAt note_when(const NoteTask& task);
// How long it is drawn, in minutes: its effort, no longer than its day has left.
i32 note_plan_length(const NoteTask& task);

// The Monday of a day's week.
std::string note_week_start(std::string_view day);

// A task on the grid: its place in the list, the day (from the first
// shown), its minutes, and of those that overlap which of how many columns.
struct NotePlanBlock {
    size_t task = 0;
    u32 day = 0;
    i32 from = -1, to = -1;  // -1: at no time
    u32 lane = 0, lanes = 1;
};
struct NotePlan {
    std::vector<NotePlanBlock> blocks;  // by day, those at no time first, then as they start
    std::vector<size_t> rest;           // still to be given a day: those of days gone by first, then those with none
};
// `days` days from `first` on; those done only if `done`. One that waits for
// another is on the grid if it has a day, but not among the rest.
NotePlan note_plan(const std::vector<NoteTodo>& tasks, std::string_view first, u32 days, std::string_view today, bool done);

// The first time at or after `from` with `length` minutes free on a day of
// the plan (`but`: a task not counted); -1: there is none.
i32 note_plan_free(const NotePlan& plan, u32 day, i32 from, i32 length, size_t but);

// The bytes of a note's text to change and what to.
struct NotePut {
    u32 from = 0, to = 0;
    std::string put;
    u32 line = 0;
};
// `was` (as it was read; looked for as note_task_tick does) put at another
// time, or given another length (minutes; 0: none said), or both. At the day
// it is due the day is not written, only the time; with neither a day nor a
// time its at: goes. None: it is not there any more, or says so already.
std::optional<NotePut> note_plan_put(std::string_view text, const NoteTask& was, const std::optional<NoteAt>& at, std::optional<u32> effort);

// "14:00", "14:00 to 15:30".
std::string note_time_text(i32 from, i32 to = -1);
// "Tue Jan 19, 14:00 to 15:30" ("" with no day).
std::string note_when_text(const NoteTask& task, std::string_view today);

}  // namespace blit

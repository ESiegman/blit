#pragma once
// What a new note starts with, from a template: a note in the notes
// folder's templates/, copied with its {{title}}, {{date}}, {{weekday}} and
// {{time}} filled in and the cursor left at its {{cursor}}. And the days of
// the daily notes: which day's a file is, the one before it and after it.
// Text in, text out: appnotes.cpp reads, makes and opens.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The templates' files, from the notes folder: "templates/daily.md" for
// "daily" (a day's note), "templates/note.md" for "note" (any other new one).
std::string note_template_file(std::string_view name);
// Whether a note (its path from the notes folder) is a template: its tasks
// are for the notes made from it, not to be done.
bool note_is_template(std::string_view path);

// A note begun: its text, and where the cursor goes in it (a line and a
// byte in it, from 0).
struct NoteStart {
    std::string text;
    u32 line = 0, col = 0;
};
// A template filled in for a note called `title`, of the day `day`
// ("2026-12-22"), at `time` ("14:05"). The cursor: at the first {{cursor}},
// else at the end. Anything else in {{ }} is left as it is.
NoteStart note_from_template(std::string_view text, std::string_view title, std::string_view day, std::string_view time);

// The time here, now: "14:05".
std::string note_time();
// The day `days` after one (before it: less than 0), and a day's name
// ("Tuesday"); "" for one that is no day.
std::string note_day_plus(std::string_view day, int days);
std::string note_weekday(std::string_view day);
// How many days `to` is after `from` (before it: less than 0; 0 where one is no day).
int note_days_between(std::string_view from, std::string_view to);

// The day a daily note is of, by its path, whole or from the notes folder
// (".../daily/2026-12-22.md"); "" for any other file.
std::string note_day_of(std::string_view path);
// The day to go to from `from`: the nearest one after it (or before it)
// that has a note (`have`: their days, in any order) or is today. After the
// last of them, the day after `from`; before the first, "".
std::string note_day_step(const std::vector<std::string>& have, std::string_view from, std::string_view today, bool after);

}  // namespace blit

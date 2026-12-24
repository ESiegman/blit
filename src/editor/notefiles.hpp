#pragma once
// The notes blit makes and writes in for the user, and the rows its pickers
// show of them: where a new note goes by the name typed and what it starts
// with, today's note, a line for Inbox.md with a link back to the code it
// is about, the link to write for a note, the open tasks. Text in, text
// out: appnotes.cpp opens, writes and asks.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notelinks.hpp"
#include "notesdb.hpp"
#include "notetasks.hpp"

namespace blit {

// A new note's file by the name typed ("classes/Compilers", with .md or
// without), from the notes folder: "classes/Compilers.md". "" for a name
// that cannot be one, and *why (nothing typed: "" too, and no why).
std::string note_new_file(std::string_view typed, std::string* why);
// A new note's place by the name typed: "classes/Compilers", in the folder
// `in` is in, or "Papers:classes/Compilers". "" and *why as note_new_file.
std::string note_new_place(std::string_view typed, std::string_view in, const NoteFolders& folders, std::string* why);

// What a new note starts with: its name as its heading, and an empty line
// to go on from.
std::string note_new_text(std::string_view file);

// A day's note, from the notes folder: "daily/2026-12-22.md" (day: as
// note_date has it).
std::string note_day_file(std::string_view day);
// Today, here: "2026-12-22".
std::string note_today();

// The file notes are captured into, from the notes folder.
inline constexpr const char* kNotesInbox = "Inbox.md";
// A captured note as Inbox.md has it: "- what it says ([main.cpp:12](/src/main.cpp#L12))\n".
// path: the file it is about ("" none), line: in it, from 0. "" for a note
// that says nothing.
std::string note_captured(std::string_view text, std::string_view path, u64 line);
// A line put after everything `have` says: a line break first, if it does
// not end with one.
std::string note_line_after(std::string_view have, std::string_view line);
// The same for a part of its own (a quote): with an empty line before it.
std::string note_part_after(std::string_view have, std::string_view part);

// The archive: what is put away of a note goes to one of its own there, in
// its own folder of notes ("archive/classes/Compilers archive.md": a name no
// link to the note itself could mean). Its tasks are not listed with the others.
std::string note_archive_file(std::string_view path, const NoteFolders& folders);
bool note_is_archived(std::string_view path, const NoteFolders& folders);

// The notes to link to from the note `in`, by path, each with its other
// names after it: what its row says, and the link that names it
// ("Compilers", "Compilers|COP 4020" by another name, "math/Groups" where
// two notes are called Groups, "Papers:Groups" in another folder, those of
// its own before them).
struct NoteChoice {
    std::string row, link, path;  // (path: its place)
};
std::vector<NoteChoice> note_choices(const NoteNames& names, std::string_view in);
// The link written: [[Compilers]], or with text of its own shown
// ([[Compilers|the class]]); text that cannot be in one is left out.
std::string note_link(std::string_view link, std::string_view shown);

// The open tasks as rows, in the order given: when it is due (overdue and
// today in words) and what is to be done, with why it cannot be yet (a loop
// of tasks that need each other, one needed that is not there); and the note
// it is in.
struct NoteTaskRow {
    std::string row, note;
};
std::vector<NoteTaskRow> note_task_rows(const std::vector<NoteTodo>& tasks, std::string_view today, const NoteFolders& folders = {});

}  // namespace blit

#pragma once
// A query in a note: a ```query block that lists the notes, the tasks, or a
// note's headings, that match, and lists them again as they change.
//
//     ```query                          ```query
//     notes: tag:paper                  tasks: path:classes
//     where: rating >= 4 and not read   where: due <= today + 7d
//     sort: rating down, name           sort: due
//     show: rating, authors             group: folder
//     ```                               ```
//
// The first line says which: "notes:" or "tasks:", with what "Find in
// notes…" would be told (nothing: all of them), or "outline: [[Thesis]]",
// that note's headings with their own properties (noteoutline.hpp; nothing:
// those of the note it is in); "where:" what they must
// have, by the notes' properties (noteprops.hpp) and what is known of each
// note and task. Here: the block read, a mistake in it said with its place;
// answered from what the index has (NoteQueryData); and the answer as the
// Markdown a note shows. Pure functions: notequeryrun.hpp asks the index.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notefolders.hpp"
#include "noteoutline.hpp"
#include "noteprops.hpp"
#include "notesdb.hpp"
#include "notetasks.hpp"

namespace blit {

// What is wrong, and where: a line of the block (from 0) and the bytes of it.
struct NoteQueryWrong {
    u32 line = 0, from = 0, to = 0;
    std::string said;  // "" nothing is
};

struct NoteQuery {
    // What a name in it means: a property, or what blit knows of every note
    // (the first five) and of every task or heading.
    enum Field : u8 { kProp, kName, kPath, kFolder, kChanged, kTags, kText, kDue, kAt, kDone, kLast, kRepeat, kEffort, kId, kStreak, kWaiting, kLevel };
    struct Name {
        Field field = kProp;
        std::string key;   // in small letters
        std::string said;  // as it was written
        u32 line = 0, from = 0, to = 0;
        bool note = false;  // "note.status": the note's, where a task or a heading has one of the name
    };
    struct Value {
        std::string text;      // as written, its quotes taken off
        bool quoted = false;   // text, whatever it looks like
        bool relative = false; // today and so many days and months more
        i32 days = 0, months = 0;
        u32 from = 0, to = 0;
    };
    enum Op : u8 { kAnd, kOr, kNot, kHas, kEq, kNe, kLt, kLe, kGt, kGe, kContains, kIn };
    struct Node {
        Op op = kHas;
        i32 a = -1, b = -1;  // (kAnd, kOr, kNot: of `nodes`)
        Name name;
        std::vector<Value> values;
    };
    struct Sort {
        Name name;
        bool down = false;
    };
    bool tasks = false, outline = false;
    std::string title;
    std::string find;  // what is after "notes:" or "tasks:"; the note an outline is of, without its brackets
    u32 find_line = 0, find_from = 0, find_to = 0;
    std::vector<Node> nodes;
    i32 where = -1;    // the one asked (-1: all match)
    std::vector<Sort> sort;
    std::vector<Name> show;
    std::vector<Name> group;  // (one, or none)
    std::vector<std::string> folded;  // the groups whose rows a table leaves out (noteview.hpp), "" those with none
    u32 limit = 0;            // (0: kNoteQueryMost)
};
inline constexpr u32 kNoteQueryMost = 200;  // rows shown, where it says no limit

// A block's own lines (without its fences). False: *wrong says what is.
bool note_query_read(std::string_view block, NoteQuery* out, NoteQueryWrong* wrong);

// What has to be known to answer one.
struct NoteQueryNeeds {
    std::vector<std::string> props;  // the properties it names, in small letters
    bool tags = false, waits = false, done = false;  // (waits: which tasks wait for others; done: those done too)
};
NoteQueryNeeds note_query_needs(const NoteQuery& q);

struct NoteQueryData {
    std::vector<NoteRecord> notes;  // those its first line finds
    std::vector<NoteTodo> tasks;    // (a tasks query's: theirs)
    std::vector<NoteOutlineRow> outline;  // (an outline's: the headings of its note, the only one in `notes`)
    std::vector<NotePropTypes> types;  // by the notes' folder
    std::vector<NotePropUse> known;    // every property there is, if one it names was not found (else none)
    NoteFolders folders;
    std::string in;  // the place of the note it is in
    std::string today;
    size_t most = kNoteQueryMost;  // rows, where it says no limit
    bool any_column = false;       // a column of a name nothing has is an empty one, not a mistake
};

struct NoteQueryAnswer {
    struct Row {
        std::string place;  // its note
        std::string said;   // the note's name, the task's or the heading's text
        i64 task = -1;      // the task's line (-1: a note, or a heading)
        u32 line = 0;       // where it is in its note
        u32 level = 0;      // a heading's (0: it is none)
        bool done = false, late = false;
        std::string due;    // (a task's)
        std::vector<std::vector<NoteValue>> cells;  // by `columns`
    };
    struct Group {
        std::string said;  // "" the rows that have none
        std::vector<size_t> rows;
    };
    NoteQueryWrong wrong;
    bool tasks = false, outline = false;
    std::string in;  // the place of the note it is in: another folder's notes are said with that one's name
    std::string title;
    std::vector<NoteQuery::Name> columns;
    std::vector<Row> rows;      // in order, as many as it may show
    std::vector<Group> groups;  // (none: it does not group them)
    std::string grouped;        // what by, as it was written
    size_t total = 0;           // how many match
    std::vector<std::string> remarks;  // what it passed over, and why
    std::vector<std::string> props;    // an outline's: the properties its note's headings have, in order
};
NoteQueryAnswer note_query_run(const NoteQuery& q, const NoteQueryData& data);

// An answer as Markdown, for a frame (noteembed.hpp's embeds have the same).
// links: its rows go to their notes, and a task's box ticks it.
std::string note_query_markdown(const NoteQueryAnswer& a, std::string_view block, const NoteFolders& folders, std::string_view today, bool links);

// What a link in one asks for.
struct NoteQueryLink {
    enum Kind : u8 { kOpen, kTick, kNote } kind = kOpen;  // the place opened; the task there ticked; the note of a name
    std::string place;  // (kNote: the name, as it was written)
    u32 line = 0;
    u32 task = 0;       // kTick: note_task_mark of the task it was
};
bool note_query_link(std::string_view url, NoteQueryLink* out);
// A task's text as a number, by which it is known to be the same one.
u32 note_task_mark(std::string_view text);

// What names mean, by themselves: a row's own name first ("text" of a task
// or a heading, "name" of a note), as show: would have them.
struct NoteQueryBuiltin {
    const char* name;
    NoteQuery::Field field;
};
std::vector<NoteQueryBuiltin> note_query_builtins(const NoteQuery& q);

// A block that starts a query, for "Insert a query…": what each is called and its lines.
struct NoteQueryStart {
    const char* said;
    const char* block;
};
const std::vector<NoteQueryStart>& note_query_starts();

}  // namespace blit

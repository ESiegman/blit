#pragma once
// A query (notequery.hpp) as a table to work in: its lines changed as its
// columns are sorted, filtered, grouped, moved and folded, so that the query
// says all that the table is; the ones kept, each a ```query block with a
// title in the note Views.md at the top of its notes folder; its rows, with
// a heading over each group; and a cell changed where its note says it: in
// the front matter, in the list under a heading (noteoutline.hpp), or in a
// task's line, the rest of the text left as it is. Pure functions:
// appnotetable.cpp draws it and writes the notes.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "noteprops.hpp"
#include "notequery.hpp"

namespace blit {

// ---- the views kept

// The note they are in, from the top of the notes folder.
inline constexpr const char* kNoteViewsFile = "Views.md";

struct NoteView {
    std::string title;
    std::string block;     // the query's lines
    u32 line = 0;          // its first line, below the fence
    u32 from = 0, to = 0;  // the bytes of them
};
// The queries of a text that have a title; the first of two with the same.
std::vector<NoteView> note_views(std::string_view text);
// The change that keeps `block` as the one titled `title` (its title: line
// written so), in that one's place or at the end ("": a whole new note).
NotePropEdit note_view_keep(std::string_view text, std::string_view title, std::string_view block);

// ---- a query's lines

// What the first line `key:` says ("" there is none), and it said: in the
// place it has, or in one of its own ("": it is taken out, but for the first
// line, which then says all). Every other line stays as it is.
std::string note_view_line(std::string_view block, std::string_view key);
std::string note_view_put(std::string_view block, std::string_view key, std::string_view says);
// Each where: line; one more, and one taken out.
std::vector<std::string> note_view_wheres(std::string_view block);
std::string note_view_where_add(std::string_view block, std::string_view test);
std::string note_view_where_drop(std::string_view block, size_t which);

// A property's name, and a value, as a line of a query has them: in quotes
// where they would mean something else without.
std::string note_view_name(std::string_view name);
std::string note_view_value(std::string_view value);

// The next way to sort by a column: up, down, not; `more`: beside those it is sorted by.
std::string note_view_sorted(std::string_view block, const NoteQuery::Name& by, bool more);
std::string note_view_columns(std::string_view block, const std::vector<NoteQuery::Name>& show);
// A group's rows left out, or back.
std::string note_view_fold(std::string_view block, std::string_view group, bool folded);

// What is typed to keep some of a column's rows, as a test for where::
// "> 3", "reading", "to read, done", "~ part of it", "none", "any". "" and
// *why: it says nothing.
std::string note_view_test(const NoteQuery::Name& column, std::string_view typed, std::string* why);

// Whether two names mean the same.
bool note_view_same(const NoteQuery::Name& a, const NoteQuery::Name& b);

// ---- its rows

struct NoteTableLine {
    static constexpr size_t kNone = ~size_t{0};
    size_t group = kNone;  // the group it is the heading of, or is in
    size_t row = kNone;    // (none: a group's heading)
    bool folded = false;   // (a heading whose rows are left out)
    bool heading() const { return row == kNone; }
};
std::vector<NoteTableLine> note_table_lines(const NoteQueryAnswer& a, const std::vector<std::string>& folded);

// What a cell shows: "Jan 20", "4", "cs, math" (a yes: "yes").
std::string note_cell_text(const std::vector<NoteValue>& values, const NoteQuery::Name& column, std::string_view today);

// ---- a cell

// What a cell is where it is written, as its note's text is now.
struct NoteField {
    enum Where : u8 { kNowhere, kFront, kHeading, kTask } where = kNowhere;
    std::string why;   // why it cannot be changed here (kNowhere)
    std::string name;  // the property's
    NotePropType type;
    bool given = false;               // Properties.md says so (else it is what the values look like)
    std::vector<std::string> values;  // as written, without quotes
    std::string wrong;                // what is wrong with them, by its type
    u32 line = 0;                     // where the text has it (else its row's)
    // As it is typed: with commas between several.
    std::string typed() const;
};
// (types: those of the row's folder. like: what the column's other values
// are, for one no type was given for.)
NoteField note_field(std::string_view text, const NoteQueryAnswer::Row& row, const NoteQuery::Name& column, const NotePropTypes& types, NotePropType::Kind like = NotePropType::kAny);
// The change that gives it what was typed ("": it is taken out). False, and
// why, for what it cannot be; an edit of nothing: it says so already.
bool note_field_put(std::string_view text, const NoteQueryAnswer::Row& row, const NoteField& field, const NoteQuery::Name& column, std::string_view typed, std::string_view today, NotePropEdit* edit, std::string* why);

}  // namespace blit

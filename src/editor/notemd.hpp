#pragma once
// blit's notes, read: a note is a Markdown file (.md) anywhere in the notes
// folder, and this finds in its text what makes it a note rather than a
// page: its front matter (tags, aliases, date), its links ([[Note]],
// [[Note#Heading|text]], ![[picture.png|480]], and Markdown's own), its
// tags (#tag, #nested/tag), its tasks (- [ ] Read chapter 4
// due:2026-01-20 every:week), its math ($...$, $$...$$), its callouts (> [!note]),
// its cells (fenced code) and the blocks links can name (... ^sampling). Each with where it is in the text, so that what
// uses it can follow it, light it, run it or rewrite it. Pure functions:
// the index over every note is notesdb.hpp's, the drawing markdown.hpp's,
// which these agree with on what is code and what is math.
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// (Everywhere here: `line` counts from 0, `from` and `to` are bytes of the
// whole text, [from, to).)

struct NoteTag {
    std::string name;  // without its #, as written: "nested/tag"
    u32 line = 0, from = 0, to = 0;
    bool front = false;  // in the front matter's tags, not the text
};

struct NoteLink {
    std::string target;   // what it names, as written: "Note", "a/b.md", "picture.png", "https://..."; "" for a place in the same note
    std::string heading;  // after its #: "Heading"
    std::string text;     // what it shows instead ("" none): after its |, or Markdown's [text] (a picture's width, its alt text)
    u32 line = 0, from = 0, to = 0;       // all of it, brackets and all
    u32 name_from = 0, name_to = 0;       // the target alone (what a rename rewrites)
    bool wiki = false;   // [[...]]; else Markdown's [text](target) or [ref]: target
    bool embed = false;  // ! in front of it: the note, or the picture, itself
    // A web page's or another program's (https:, mailto:), not a file's.
    bool outside() const;
};

// How a task comes back once it is done: every:2weeks counts from the day it
// was due, after:2weeks from the day it is done.
struct NoteRepeat {
    enum Unit : u8 { kDay, kWeek, kMonth, kYear, kNamed };
    bool after = false;
    Unit unit = kDay;
    u32 n = 1;     // every so many of them
    u8 days = 0;   // kNamed's: bit 0 is Sunday (every:mon,thu; every:weekday)
    u32 on = 0;    // the day of the month it is meant for, where a short month moved it (every:month@31); 0: the day it is due
};
// One read as written, "every:month@31"; none: it is not one.
std::optional<NoteRepeat> note_repeat(std::string_view word);

// When a task is to be worked on, which is not when it is due:
// at:2026-01-18T14:00, at:2026-01-18 (that day, at no time of it), at:14:00
// (the day it is due).
struct NoteAt {
    std::string day;  // "" the day it is due
    i32 minute = -1;  // of the day; -1: none said
};
// One read, what is after "at:"; none: it is not one. And one written.
std::optional<NoteAt> note_at(std::string_view says);
std::string note_at_text(const NoteAt& at);

// A word of a task's line that says something of it, not what is to be done.
struct NoteTaskWord {
    enum Kind : u8 { kDue, kRepeat, kLast, kStreak, kId, kNeeds, kEffort, kAt, kState };
    Kind kind = kDue;
    u32 from = 0, to = 0;
};

struct NoteTask {
    std::string text;    // what is to be done, the words below left out
    std::string due;     // due:2026-01-20: "2026-01-20", "" none
    std::string repeat;  // every:week or after:week, as written (note_repeat reads it), "" none
    std::string last;    // done:2026-01-13: the day one that repeats was last done
    std::string id;      // id:lexer: what others call it
    std::vector<std::string> needs;  // needs:lexer,parser: the ids of those to be done first
    u32 effort = 0;      // effort:1h30m, in minutes; 0: it does not say
    std::string at;      // at:2026-01-18T14:00: "2026-01-18T14:00", as written (note_at reads it), "" none
    std::string state;   // state:doing: the project board's column it is in (kanban.hpp; not in the index)
    i32 streak = -1;     // streak:12: a habit, done so many times in a row; -1: it is none
    u32 line = 0;
    u32 mark = 0;      // the byte between its brackets: ' ', or 'x' once done
    u32 indent = 0;    // the columns before its bullet (one under another is further in)
    bool done = false;
    u32 end = 0;       // the end of what its line says
    std::vector<NoteTaskWord> words;  // (in order; not in the index)
};

struct NoteMath {
    std::string tex;  // between its dollars
    u32 line = 0, from = 0, to = 0;  // the dollars with it
    bool block = false;  // $$...$$ on lines of its own (or \[...\])
};

struct NoteHeading {
    std::string text;
    u32 line = 0;
    u32 level = 1;
};

struct NoteCallout {
    std::string kind;   // in small letters: "note", "definition", "warning", any other
    std::string title;  // after its brackets, "" none
    u32 line = 0, end = 0;  // the quote's lines, [line, end)
    char fold = 0;      // '-' starts shut, '+' open but can be shut, 0 neither
};

struct NoteCell {
    std::string lang;  // the first word after the fence, in small letters ("python"); "" none
    std::string info;  // all that is after the fence
    u32 line = 0, end = 0;  // its lines with its fences, [line, end)
    u32 from = 0, to = 0;   // the code's bytes, whole lines (in a quote or a list, with what is in front of each: note_cell_code)
    u32 indent = 0;    // the columns the fence is in by
    u32 quote = 0;     // the >s it is in
    bool closed = false;  // it has its closing fence
    // What the cell above it said, saved in the note, or a live result
    // (noteresult.hpp): not a cell to run.
    // Nor is a query (notequery.hpp).
    bool output() const { return lang == "output" || lang == "result" || lang == "query"; }
};

// A block of a note with a name of its own, for links to it alone
// ([[Note#^sampling]]): what its last line ends with, "^sampling", or a line
// with nothing else, under it (a table's, a cell's). A paragraph, a list's
// item with what is under it, a table's row, a heading's section, a callout.
struct NoteBlock {
    std::string id;    // without its ^
    std::string text;  // what it says, in one line: no bullet, no ^id
    u32 line = 0, end = 0;  // its lines, [line, end)
    u32 from = 0, to = 0;   // the ^id
    bool apart = false;     // that is on a line of its own, under the block
    bool row = false;       // a table's row
};

// One line of the front matter, "status: reading": a property of the note
// (noteprops.hpp has their types).
struct NoteProp {
    std::string name;                 // as written
    std::vector<std::string> values;  // without their quotes; a link with its brackets, "[[Groups]]"
    u32 line = 0, end = 0;            // its lines, [line, end)
    u32 from = 0, to = 0;             // the bytes of what is after its colon, no comment (none there: both 0)
    bool list = false;                // written [a, b], or as lines "- a"
    bool nested = false;              // it holds what is neither a value nor a list of them
};

struct NoteFront {
    std::vector<NoteProp> props;  // every key, in order (those below too)
    std::vector<std::string> aliases;
    std::vector<std::string> code;  // code: ~/Dev/uart, the projects whose code meets its requirements: folders, or their names alone
    std::string date;  // "2026-12-18", "" none (or not a date)
    bool runbook = false;  // runbook: a runbook, or a run of one (runbook.hpp): its tasks are its steps, not in the lists of what is to be done
    u32 lines = 0;     // how many it takes at the note's top, its ---s with them (0: there is none)
};

struct Note {
    NoteFront front;
    std::vector<NoteHeading> headings;
    std::vector<NoteLink> links;
    std::vector<NoteTag> tags;  // the front matter's first
    std::vector<NoteTask> tasks;
    std::vector<NoteMath> math;
    std::vector<NoteCallout> callouts;
    std::vector<NoteCell> cells;
    std::vector<NoteBlock> blocks;  // those with an id
    // What is text and nothing else, but for the cells: `code` in a line,
    // indented code, comments, <pre> and the like: [from, to), in no order.
    std::vector<std::pair<u32, u32>> verbatim;
};

// A note's text read. Each list is in the order of the text. Never fails:
// what is not closed ("[[Note", "$x") is text.
Note note_read(std::string_view text);

// What a line of a note is: for what shows a note's lines one by one, each
// where it is (notelive.hpp). In what note_read makes of it all.
struct NoteLine {
    enum Kind : u8 {
        kBlank,
        kText,       // a paragraph's, or a table's: what it says is for the reader of it
        kHeading,    // of a level (# or ##, or with a line of = or - under it)
        kUnderline,  // that line of = or -
        kRule,       // ---
        kFence,      // ```python
        kCode,       // and its code
        kFenceEnd,
        kIndented,   // code, by its indentation
        kMath,       // $$ to $$, each line
        kHtml,       // a comment, <pre> and the like, each line
        kDefinition, // [label]: address
        kFront,      // the front matter, its ---s with it
    } kind = kBlank;
    u8 level = 0;      // a heading's
    u8 quote = 0;      // the >s it is in
    u8 depth = 0;      // the list items it is in
    bool item = false; // it starts one (the innermost)
    bool title = false;  // it is a callout's first line
    i32 callout = -1;  // the innermost callout it is in, of note_lines' own
    u32 text = 0;      // where what it says starts, past the >s, bullets and [ ] in front of it (in the line)
    u32 mark = 0;      // where the innermost item's bullet is (in the line)
    u32 box = ~0u;     // and its task's [ (~0u: it is none)
    u32 head = 0;      // the first line of the lines that go together: a paragraph's, a cell's, math's
    bool operator==(const NoteLine&) const = default;
};
// Every line's, in order (a text that ends with a line break has an empty
// one after it, as an editor has it), and the callouts.
std::vector<NoteLine> note_lines(std::string_view text, std::vector<NoteCallout>* callouts);
// The block a line is in (the smallest of them), with an id or not; one
// without: `from` and `to` are where " ^id" can be put, or, `apart`, a line
// for it. False: the line is in none (blank, or front matter).
bool note_block_around(std::string_view text, u32 line, NoteBlock* out);
// Whether an id is a requirement's: capitals and a number, "REQ-7",
// "SYS-UART-12", "FR-2.1". (A block with one is a requirement: reqtrace.hpp.)
bool note_requirement(std::string_view id);

// A cell's code by itself: each line without the quote's >s and the
// indentation of its fence.
std::string note_cell_code(std::string_view text, const NoteCell& cell);

// For each line of its code, the bytes of that in front of it. (A tab
// that goes past the fence's column is left: it is code's too.)
std::vector<u32> note_cell_cuts(std::string_view text, const NoteCell& cell);

// Whether a file is a note by its name (.md), and what a note is called: its
// file's name without the .md ("classes/Compilers.md": "Compilers").
bool note_file(std::string_view path);
std::string_view note_title(std::string_view path);

// How long the tag's name at s's start is (letters of any language, digits,
// _ and -, parts between single slashes; a letter somewhere: #12 is not one).
size_t note_tag_length(std::string_view s);

// What an effort: says, in minutes ("1h30m", "45m", "1.5h"); 0: it is none.
u32 note_effort(std::string_view s);

// Whether s is a day that exists, written 2026-01-20.
bool note_date(std::string_view s);

}  // namespace blit

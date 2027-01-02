#pragma once
// What a note's cells said, saved in the note: which of its cells can be
// run and by which kernel, the outputs saved under each and whether they are
// of the code as it is now, and new ones put in their place. Pure: text in,
// text and changes out.
//
// The outputs are right after the cell's closing fence:
//
//     ```python
//     print(6 * 7); plot()
//     ```
//     ```output run:9f3a01c2
//     42
//     ```
//     ![[cell-9f3a01c2-51d0e7aa.png]]
//
// ```output is text, ```output error an error, ```output md what is drawn as
// Markdown (a table, a formula). "run:" is a hash of the code that gave them:
// the cell's, and that of the cells of its kernel above it, which it can
// depend on. Where the note's own hash is another now, they are out of date.
// A picture is a file of the note's, known by its name ("cell-", the run,
// what is in it), so that any other Markdown program shows it too.
//
// A cell can be made of others (noteblocks.hpp: <<name>>), and say what it
// depends on in place of all the cells above it: "uses=load,data.csv", blocks
// of the note by their names and files. Where there are files, the hash's
// last four digits are theirs.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "celloutput.hpp"
#include "common.hpp"
#include "notemd.hpp"

namespace blit {

// The kernel a cell of this language (the word after its fence) runs in:
// "python", "bash" (sh and shell too), "zsh", else the language itself, by
// its usual name ("julia", "r", "javascript"). "": not code to run (none
// given, text, data, a diagram, markup). "sql" (duckdb too) has none of its
// own: it is run in the one that has the data (kernelsql.hpp).
std::string note_kernel(std::string_view lang);
// SQL that names its database (-- blit: query ADDRESS) runs on that, in no
// kernel: "sql ADDRESS" is what stands in a kernel's place for the cells of
// each. Whether it is one, and the language of any kernel's cells ("sql").
inline bool note_database(std::string_view kernel) { return kernel.starts_with("sql "); }
inline std::string note_cell_language(const std::string& kernel) { return note_database(kernel) ? "sql" : kernel; }

struct NoteSaid {
    enum Kind : u8 { kText, kError, kMarkdown, kPicture } kind = kText;
    std::string text;      // a picture's: its file's name
    u32 width = 0;         // a picture's: the width it is to have (0: its own)
    u32 line = 0, end = 0; // where it is saved, [line, end)
};

// What a cell says it uses, or a block that is in it.
struct NoteRunUse {
    static constexpr u32 kNone = ~0u;
    u32 cell = kNone;       // a cell, by its place in note_run_cells
    std::string file;       // else a file, as written
    std::string code_hash;  // else a block that is not run (data): of what it is
};

struct NoteRunCell {
    NoteCell cell;
    std::string kernel;
    u32 nth = 0;       // which of its kernel's cells it is, from 1
    std::string code;  // without the line break at its end, the blocks it includes in their places
    std::vector<u32> lines;  // the note's line of each line of that (none: it includes nothing, and they are its own)
    std::string wrong;       // why it cannot be put together, with the line
    std::string name;        // it is a named block (name=)
    // It is a part of another cell, or of a file (file=): run by itself when
    // that is asked for, not with the others, which do not count on it.
    bool apart = false;
    bool says_uses = false;  // it says what it depends on
    std::vector<NoteRunUse> uses;
    std::vector<NoteSaid> said;  // what is saved under it
    u32 end = 0;       // the line after all of that (the cell's own end: nothing is)
    std::string run;   // the hash that is of ("" there is none)
    std::string now;   // the hash a run would have now ("????" for its files' part, not known)
    std::vector<std::string> files;  // those it depends on, as written, in the order of their names
    bool stale = false;  // `run` is not `now`

    // The note's line of a line of its code (from 0).
    u32 note_line(size_t of) const;
};
// A hash of what is in a file, by its name as written ("" not known, "-" it is not there).
using NoteUsedFiles = std::function<std::string(const std::string&)>;
// A note's cells that can be run (those with a closing fence), in order.
// Without `files` a cell that uses one is out of date by its code alone.
std::vector<NoteRunCell> note_run_cells(std::string_view text, const NoteUsedFiles& files = {});

// Those of the cells above cell `k` that it can depend on: its kernel's; for
// SQL, which reads any kernel's data frames, every one's that has them; and
// SQL whose rows have a name (-- blit: as NAME), which are given to them all.
// SQL on a database: those above that write to the same one. Not those that
// are a part of something else.
std::vector<size_t> note_run_above(const std::vector<NoteRunCell>& cells, size_t k);
bool note_frames(std::string_view kernel);  // (whether it can have data frames: a shell has none, nor a database, nor what blit runs of C, C++, Lua and MATLAB)

// The hash of a run of a cell: of its code, and what it could depend on
// (note_run_above, or what it says it uses). `code`: a cell's
// code as it last ran, by its place (its own too).
std::string note_run_hash(const std::vector<NoteRunCell>& cells, size_t of, const std::function<const std::string&(size_t)>& code, const NoteUsedFiles& files = {});

// The cells to be run for all of them to be as the note is now: those not
// `done` (what they gave is there, of their code now), and those they depend
// on that are not `live` (run in their kernel as it is now).
std::vector<size_t> note_cells_due(const std::vector<NoteRunCell>& cells, const std::vector<bool>& done, const std::vector<bool>& live);

// An edit to the text: [from, to) replaced.
struct NoteEdit {
    size_t from = 0, to = 0;
    std::string text;
};
// What is saved under a cell made `said`, of the run `run`: the least that
// changes. `picture`: a picture's link, by its file's name and the width it
// is to have. False: it says that already.
bool note_said_put(std::string_view text, const NoteRunCell& cell, const std::vector<NoteSaid>& said, const std::string& run,
                   const std::function<std::string(const std::string& name, u32 width)>& picture, NoteEdit* out);

// A picture's name, of a run, by what is in it: "cell-9f3a01c2-51d0e7aa.png";
// and whether a file has such a name.
std::string note_said_picture(std::string_view run, std::string_view bytes, std::string_view ending);
bool note_said_picture(std::string_view name);

// The text with those out of date marked, for what draws them (markdown.cpp:
// "stale" after ```output, a picture's text kStalePicture); as many lines.
std::string note_outputs_marked(std::string_view text);

}  // namespace blit

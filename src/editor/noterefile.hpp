#pragma once
// A task or a section of a note moved to another note (or elsewhere in its
// own): what goes with it (a task's own list and text, a section's smaller
// headings), where it is put, and what every link asks for to go on going
// where it went: those to a heading that moved, those of the text that
// moved, and the [ref]: and [^1]: lines it uses. Pure functions over the
// notes' texts: appnotemove.cpp asks, reads and writes.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notelinks.hpp"
#include "notemd.hpp"

namespace blit {

// What is moved: whole lines of a note.
struct NotePiece {
    std::string why;       // why there is none ("" there is)
    bool section = false;  // else a task
    std::string name;      // the heading, or what is to be done
    u32 line = 0;          // its first line, from 0
    u32 from = 0, to = 0;  // (bytes of the text)
};
// The task on a line with what is under it; else (or `section`) the section
// the line is in, its heading and all up to the next as large.
NotePiece note_piece(std::string_view text, u32 line, bool section = false);

// Where one can be put in a note: under a heading (its line; `depth`: how
// far in it is), after what is there. Those of the piece itself, if it is of
// this note, are left out.
struct NoteUnder {
    std::string name;
    u32 line = 0, depth = 0;
};
std::vector<NoteUnder> note_unders(std::string_view text, const NotePiece* own = nullptr);

struct NoteTextEdits {
    std::string path;  // its place (notefolders.hpp)
    std::vector<NoteLinkEdit> edits;  // (in the order of the text, none overlapping)
};
struct NoteRefiled {
    std::string why;  // why it cannot be ("" it can)
    std::vector<NoteTextEdits> notes;
    u32 links = 0;  // changed
    u32 lost = 0;   // that go to another heading now, as two in one note are called the same
    u32 shut = 0;   // that go nowhere until their folder may link to the others
    u32 line = 0;   // where it is now, once all is changed
};
// The edits that move `piece` from the note `from` to `to`: under the
// heading on the line `under` of it, or (-1) a task after what is under its
// title, a section at its end. `texts`: these two notes (`to`: what a new
// one starts with) and all others with a link to `from`; `names`: every
// note, with `to`; `disk`: whether a file that is no note is at a place, as
// note_move_edits asks. To another folder of notes: links go on as when a
// note is moved there.
NoteRefiled note_refile(const NotePiece& piece, const std::string& from, const std::string& to, i64 under, const std::map<std::string, std::string>& texts, const NoteNames& names,
                        const NoteFiles& disk);

// A text with edits (in order) made to it.
std::string note_edited(std::string_view text, const std::vector<NoteLinkEdit>& edits);

}  // namespace blit

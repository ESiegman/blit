#pragma once
// The notes about where one is: those that link to the file in front or to
// the place in it, name it or what the cursor is in, or share its tags, and
// why each is there (said by rules, each one shown: nothing is guessed).
// Pure functions over a note's text; NotesDb::here (notesdb.hpp) finds the
// notes to read, appnoteshere.cpp follows the cursor and draws the rows.
// And the notes taken off the list, kept in blit's own database
// (blitstate.hpp).
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "notefolders.hpp"
#include "notesdb.hpp"

namespace blit {

class StateDb;

// A name at the cursor: the word there, or a definition the cursor is in.
struct NotePlaceName {
    std::string text;
    // It tells itself from a word of plain text (next_token, uartRx, DMA, a
    // class called Lexer): looked for all over a note. One that does not
    // (count, data) is only in `code`.
    bool telling = false;
    bool operator==(const NotePlaceName&) const = default;
};

// Where one is.
struct NotePlace {
    std::string path;                  // the file, whole ("" none)
    std::string rel;                   // and from its project's folder ("" outside one)
    std::string note;                  // a note's place ("" any other file)
    std::vector<NotePlaceName> names;  // the innermost first
    std::string within;                // the innermost definition the cursor is in ("" none)
    u32 line = 0;                      // the cursor's line, and the lines of that definition
    u32 first = 0, last = 0;           // (none: the cursor's line alone)
    u32 page = 0;                      // a PDF's page on show, from 1 (0: it is no PDF)
    bool any_case = false;             // the language's names are the same in capitals
    // What its text says (note_place_read):
    std::vector<std::string> tags;      // in small letters
    std::shared_ptr<const Note> self;   // a note's own
    std::string title() const;          // what the file is called ("lexer.cpp"; a note's name)
    std::string here() const;           // and the place in it: "next_token", "page 47", "line 12"
};

// A definition around the cursor, the outermost first, as a syntax tree has
// it (kind: as a language server numbers them).
struct NotePlaceScope {
    std::string name;
    u8 kind = 0;
    u32 first = 0, last = 0;  // its lines
};
// The names at a byte of a line of code, and the definitions around it, put
// in the place.
void note_place_code(NotePlace* place, std::string_view line, size_t at, const std::vector<NotePlaceScope>& around, std::string_view lang);

// What a file's text says of itself: the tags in its comments (#dma), or, a
// note's, its own tags and headings.
struct NotePlaceText {
    std::vector<std::string> tags;
    std::shared_ptr<const Note> self;
};
NotePlaceText note_place_read(std::string_view text, std::string_view lang, bool note);

// Why a note is there, the strongest first.
enum class NoteWhy : u8 { kLinksHere, kLinksFile, kNames, kNamesFile, kTag };
struct NoteReason {
    NoteWhy why = NoteWhy::kLinksHere;
    std::string what;                // the name, or the tag without its #
    u32 line = 0, from = 0, to = 0;  // where the note says so (bytes of its text; from == to: its own name says it)
};
// Whether a link of the note `in` goes to the place's file (1), or to the
// very place (2: its line in the definition the cursor is in, its page, its
// heading, a name there); 0: elsewhere. names: read only for a place that is
// a note's.
int note_link_here(const NoteLink& link, std::string_view in, const NotePlace& place, const NoteNames& names);
// Every reason a note's text gives but its tags, the strongest first, then
// in the order of the text; a line once for each.
std::vector<NoteReason> note_reasons(const Note& note, std::string_view text, std::string_view path, const NotePlace& place, const NoteNames& names);
// What of a file's name is looked for in a note's text: "lexer.cpp"; and
// without its ending, where that tells itself from a word ("uart_rx").
std::vector<std::string> note_place_file_names(const NotePlace& place);

struct NoteHereHit {
    NoteWhy why = NoteWhy::kLinksHere;
    std::string what;
    std::string as;  // a tag's: the note that links to the file and gave it the tag ("" the file's own)
    NoteHit at;
};
struct NoteHere {
    std::string path;  // its place (notefolders.hpp)
    i64 modified = 0;
    std::vector<NoteHereHit> hits;  // the strongest first
};

// A note taken off the list: for one file, or for all ("").
using NoteHidden = std::set<std::pair<std::string, std::string>>;  // (the note, the file)

// The list's rows: a heading for each reason, under it the notes whose
// strongest it is, with the lines that say so and what else there is; and
// last those hidden.
struct NoteHereRow {
    enum Kind : u8 { kSection, kNote, kLine, kAlso };
    Kind kind = kSection;
    std::string key;   // a section's: what it is shut by
    bool open = true;
    u32 note = 0, hit = 0;    // (of the notes; kLine: of its hits)
    bool hidden = false;      // under "Hidden"
    std::string text, count;  // what it says; and, quieter, at its end
};
inline constexpr const char* kNotesHidden = "hidden";  // (its section's key: in `folded` it is open, any other shut)
std::vector<NoteHereRow> note_here_rows(const std::vector<NoteHere>& notes, const NotePlace& place, const NoteHidden& hidden, const std::set<std::string>& folded, const NoteFolders& folders = {});

// The notes hidden, in blit's own database, by notes folder.
NoteHidden notes_hidden_read(StateDb& db, const NoteFolders& folders);
bool notes_hidden_set(StateDb& db, const NoteFolders& folders, const std::string& note, const std::string& file, bool hide);
// A file or a folder renamed, as whole paths: a note's or a file's row goes with it.
bool notes_hidden_moved(StateDb& db, const NoteFolders& folders, const std::string& from, const std::string& to);

}  // namespace blit

#pragma once
// Links between notes: which note a link names (by its name, its path or
// another name it goes by), the names offered after "[[" as one is typed,
// the heading a link goes to, a note's name written without a link to it,
// what a moved or renamed note asks of every link, and the rows of the
// Links and Tags tabs. Pure functions over what the index has
// (notesdb.hpp) and a note's text: appnotelinks.cpp asks, opens and writes.
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"
#include "notemd.hpp"

namespace blit {

struct NoteInfo;
struct NoteHit;

// Every note by what links call it. A [[link]] names a note by its path
// from the notes folder, else the end of its path ("math/Groups"), else its
// file's name, else one of its other names; of several, the one beside the
// note the link is in, then the one nearest the top. A Markdown link names
// a file from the note's own folder, else from the top. Capitals make no
// difference. (Paths here are from the notes folder, with .md.)
class NoteNames {
public:
    NoteNames() = default;
    // (folder: the notes folder's whole path, for links that write it out.)
    NoteNames(const std::vector<NoteInfo>& notes, std::string folder);

    struct One {
        std::string path;
        std::vector<std::string> aliases;
        i64 modified = 0;
    };
    const std::vector<One>& notes() const { return notes_; }
    const std::string& folder() const { return folder_; }
    // The note at a path, and the one a link in the note `in` goes to (one
    // with no name, "#Heading": that note): its place in notes(), -1 none.
    i32 at(std::string_view path) const;
    i32 find(const NoteLink& link, std::string_view in) const;
    // The name a [[link]] to it has: its own, or its path where another has
    // that too. "" for one no [[link]] can say ("C# basics").
    std::string link_name(u32 note) const;
    // A link to it from the note `in`, showing `shown` ("" its name).
    std::string link_to(u32 note, std::string_view in, std::string_view shown, bool in_table = false) const;

    // A name to complete: a note's own, or another it goes by.
    struct Name {
        std::string text, low;
        u32 note = 0;
        bool alias = false;
    };
    const std::vector<Name>& names() const { return names_; }

private:
    i32 best(const std::vector<u32>& of, std::string_view in) const;
    std::string folder_;
    std::vector<One> notes_;
    std::vector<Name> names_;
    std::unordered_map<std::string, std::vector<u32>> by_path_, by_title_, by_alias_;  // (in small letters)
};

// A Markdown link's target with its %20s and backslashes read.
std::string note_target_text(std::string_view target);
// A Markdown link's target as the file it names, from the notes folder's
// top: its %20s and backslashes read, the folder `in` is in put before it.
// "" for one outside the notes folder.
std::string note_target_path(std::string_view target, std::string_view in, std::string_view folder);
// The same as a whole path, wherever that is.
std::string note_target_whole(std::string_view target, std::string_view in, std::string_view folder);

// Where pictures and files put into notes are kept, in the notes folder.
inline constexpr const char* kNoteAttachments = "attachments";
// Where a file a link in the note `in` names may be, from the notes folder,
// the first that is there being it: beside the note, from the top, and (a
// [[link]]'s) in attachments. (After those a [[link]]'s is looked for
// anywhere by its name.)
std::vector<std::string> note_file_places(const NoteLink& link, std::string_view in, std::string_view folder);
// What puts a file into the note `in`, `embed`ded or as a link: ![[plot.png]]
// or [notes.pdf](../files/notes.pdf). `path`: from the notes folder, or, of
// one outside it, whole. `there` says what is in the notes folder: a name
// alone is written only where it finds this file and no other.
std::string note_file_link(std::string_view path, std::string_view in, bool embed, std::string_view folder, const std::function<bool(const std::string&)>& there);

// Whether a link's target is a file's name, by its extension, and not a
// note's ("main.cpp"; "Release 1.2" is a note's).
bool note_names_file(std::string_view target);
// Whether a [[link]] can say this name (one with a ], | or # in it: no).
bool note_sayable(std::string_view name);

// Where a [[ is being typed: the name so far starts at `from` and ends at
// the cursor, `tail` bytes after the cursor are the rest of the link (its
// ]] with it). `line`: the cursor's line; `at`: the cursor in it. False: it
// is not in the name of one (past its | or #, or its ]]).
struct NoteTyping {
    size_t from = 0, tail = 0;
};
bool note_typing(std::string_view line, size_t at, NoteTyping* out);

// The names that go with what is typed, the best first, `most` at most:
// those that start with it, those with a word that does, those with it
// anywhere, those with its letters in order. Nothing typed: the notes
// changed last.
std::vector<u32> note_complete(const NoteNames& names, std::string_view typed, size_t most);

// The link at a byte of a note's text (null: none is there).
const NoteLink* note_link_at(const Note& note, size_t at);
// The line a link's heading is on, from 0 ("Parsing", "Parsing#Trees" the
// last of them, or as a web page's anchor: "parse-trees"), or the block's
// ("^sampling") it names; -1: no such one.
i64 note_heading_line(const Note& note, std::string_view heading);

// The block a link's heading names ("^sampling", in either case); null: it
// names a heading, or no block there is.
const NoteBlock* note_block(const Note& note, std::string_view heading);
// An id for a block that has none: its first words ("the-receiver-samples"),
// one no other block of the note has.
std::string note_block_name(const Note& note, std::string_view text);

// Where a note's text says one of `names` (whole words, in either case)
// with no link there: not in code, comments, math, tags, the front matter
// or a link's own text. In the order of the text; the longest name where
// two are in one place.
struct NoteMention {
    u32 line = 0, from = 0, to = 0;  // (bytes of the text)
};
std::vector<NoteMention> note_mentions(std::string_view text, const std::vector<std::string>& names);

// ---------------------------------------------------------------- moved

// Notes, or folders of them, moved: each from and to, from the notes folder.
using NoteMoves = std::vector<std::pair<std::string, std::string>>;
std::string note_moved_to(const NoteMoves& moves, const std::string& path);
std::string note_moved_back(const NoteMoves& moves, const std::string& path);

// The notes as they were before the moves, and as they are after them, from
// what the index says at some time in between.
struct NoteMoved {
    NoteMoves moves;
    NoteNames before, after;
};
NoteMoved note_moved(std::vector<NoteInfo> notes, NoteMoves moves, const std::string& folder);

struct NoteLinkEdit {
    u32 from = 0, to = 0;  // (bytes of the text)
    std::string text;
};
// What makes a link of the note `in` go to the note `to` of names, written
// the way it is (by name or by path, with .md or without): its text stays,
// and its heading too, unless `heading` is another. And a Markdown link's target for a file at `path` (from
// the notes folder).
NoteLinkEdit note_link_aimed(std::string_view text, const NoteLink& link, std::string_view in, const NoteNames& names, u32 to, std::string_view heading = {});
std::string note_target_written(std::string_view text, const NoteLink& link, std::string_view path, std::string_view in, std::string_view folder);
// The edits that keep every link of a note going where it went before the
// moves (`now`: where that note is after them): only what names the note is
// changed, not its heading nor its text, and only where it would go
// elsewhere, or nowhere. `there`: whether a file that is no note (a
// picture) is at a path now.
std::vector<NoteLinkEdit> note_move_edits(std::string_view text, const Note& note, const std::string& now, const NoteMoved& how, const std::function<bool(const std::string&)>& there);
// Whether a link would need one (without its place: as the index has it).
bool note_link_moved(const NoteLink& link, const std::string& now, const NoteMoved& how);

// ---------------------------------------------------------------- the tabs' rows

// The Links tab: a section's heading, shut or open; in Outline a heading of
// the note; in the others a note, and under it the lines of it.
struct NoteRow {
    enum Kind : u8 { kSection, kHeading, kNote, kLine, kTag };
    Kind kind = kSection;
    u8 section = 0;    // (NoteSection)
    bool open = true;  // a section's, a tag's: what is in it shown
    u32 depth = 0;
    u32 index = 0;     // the heading, the hit (kNote: its first), the tag's use (its first)
    std::string text, note;  // what it says; and, quieter, how many
};
enum NoteSection : u8 { kNoteOutline, kNoteBacklinks, kNoteMentions, kNoteSections };
std::vector<NoteRow> note_link_rows(const std::vector<NoteHeading>& outline, const std::vector<NoteHit>& backlinks, const std::vector<NoteHit>& mentions, bool more_mentions, const std::set<u8>& shut);

// A tag where it is written.
struct NoteTagAt {
    std::string name, path;
    u32 line = 0, col = 0;
};
// The Tags tab: the tags as a tree (math over math/algebra), each with how
// many notes have it or one nested in it; under one that is open, its
// nested ones and then the notes that have it itself. `open`: in small letters.
std::vector<NoteRow> note_tag_rows(const std::vector<NoteTagAt>& uses, const std::set<std::string>& open);
// The tag a kTag row is, in small letters: "math/algebra".
std::string note_tag_key(const std::vector<NoteTagAt>& uses, const NoteRow& row);

}  // namespace blit

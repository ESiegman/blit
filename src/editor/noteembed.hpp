#pragma once
// A note as it is shown: what only notes can say written as Markdown the
// preview (markdown.hpp) and the pages (docpdf.hpp) draw. ![[Note]] and
// ![[Note#Heading]] become what is in that note, in a frame of its own
// under its name, with what is embedded there too; ![[plot.png|480]] a
// picture that wide, on lines of its own wherever in a sentence it is; any
// other file, and [[Note]], a link. Each line is still known by the line of
// the note it comes from. Text in, text out: what a link names and what is
// in it is asked of a NoteLookup.
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notelinks.hpp"

namespace blit {

inline constexpr const char* kNoteQueryFence = "```query\n";

// (Paths of notes here are their places: from the notes folder, with .md;
// notefolders.hpp.)
struct NoteLookup {
    // The note a link in the note `in` names; "" none.
    std::function<std::string(const NoteLink& link, const std::string& in)> note;
    // A note's text. False: it cannot be read.
    std::function<bool(const std::string& path, std::string* text)> read;
    // Another file a link names, its whole path; "" none.
    std::function<std::string(const NoteLink& link, const std::string& in)> file;
    // Whether a file of this name is a picture.
    std::function<bool(std::string_view path)> picture;
    // A ```result block (noteresult.hpp) as Markdown, by its own lines; `line`:
    // where it is in the note shown, from 0 (-1: in one embedded in it).
    // None: it stays as it is written. A ```query block (notequery.hpp) is one
    // too: its lines after kNoteQueryFence.
    std::function<std::string(const std::string& block, i64 line)> result;
    // Why a link in the note `in` may not go where it says ("" it may; null: they all may).
    std::function<std::string(const NoteLink& link, const std::string& in)> shut = {};
    std::string home;    // what the first folder is called in the notes of another
    bool sure = true;    // every note there is is known (else a note not found is not said to be missing)
    bool links = true;   // links to notes are links, to "note:PATH#HEADING" (else their text)
};

struct NoteShown {
    std::string text;
    std::vector<u32> lines;           // each line's own in the note, from 0
    std::vector<std::string> embeds;  // the notes shown in it
    std::vector<std::string> results;  // the result blocks in it and in those, as NoteLookup::result has them
    std::vector<std::string> wrong;   // what could not be shown, and why
    bool missing = false;             // a file it names was not found
    u32 line_of(u32 line) const { return lines.empty() ? line : lines[std::min<size_t>(line, lines.size() - 1)]; }
};
NoteShown note_shown(std::string_view text, const std::string& in, const NoteLookup& at);

// What a "note:" link of a shown note goes to: the link it stands for.
// *place: its target is a note's place, not a name as it was written.
bool note_shown_link(std::string_view url, NoteLink* out, bool* place = nullptr);

// A file's path as a link's address: nothing in it that means something to a
// Markdown link, a table or an HTML attribute.
std::string note_file_address(std::string_view path);
std::string note_file_unaddress(std::string_view address);

// The notes' folders as a lookup's source (a worker's calls).
struct NoteSources {
    NoteFolders folders;
    std::shared_ptr<const NoteNames> names;  // null: not read yet
    bool sure = false;                       // (and those are all there are)
    std::map<std::string, std::string> open;  // the notes open with changes not saved: their text
    std::function<std::string(const std::string& folder, std::string_view name)> named;  // a file by its name, wherever in a folder (its whole path) it is, "" none (null: looked for where it most likely is, not everywhere)
    std::function<bool(std::string_view)> picture;
    std::function<std::string(const std::string& block, i64 line)> result;  // (as NoteLookup's)
};
NoteLookup note_lookup(NoteSources of);

}  // namespace blit

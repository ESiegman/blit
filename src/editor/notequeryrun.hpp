#pragma once
// A note's query asked of the notes' index (notequery.hpp, notesall.hpp),
// on a worker: the notes with changes not saved as their tabs have them,
// only the folders its own note may link to, no templates, and nothing from
// the archive unless the query names it.
#include <map>
#include <memory>
#include <string>

#include "notequery.hpp"

namespace blit {

class NotesAll;

struct NoteQueryAsk {
    std::string block;  // its own lines
    std::string in;     // the place of the note it is in
    std::shared_ptr<const std::map<std::string, std::string>> unsaved;  // the notes open with changes, by place (null: none)
    std::string today;
    size_t most = kNoteQueryMost;  // (NoteQueryData's)
    bool any_column = false;
};
// (null: there is no index to ask.) types: what each folder's Properties.md says.
NoteQueryAnswer note_query_ask(NotesAll* db, const NoteQueryAsk& ask, std::vector<NotePropTypes>* types = nullptr);

// The query with a show: line, where it has none, for a table to be worked in:
// the properties that most of its notes have; when a task is due and its
// note; those of an outline's headings.
std::string note_query_shows(NotesAll* db, const NoteQueryAsk& ask);

// The same as Markdown (`links`: note_query_markdown's), with no index open
// yet: for a page. cache: where the indexes are kept.
std::string note_query_page(const NoteQueryAsk& ask, const NoteFolders& folders, const std::string& cache, bool links);

// What is wrong in a note, each at its place (from 0): a query in it that
// cannot be answered, a property that is not what Properties.md says it is,
// a type there that is none.
struct NoteMistake {
    u32 line = 0, col = 0;
    std::string said;
    bool operator==(const NoteMistake&) const = default;
};
std::vector<NoteMistake> note_mistakes(NotesAll* db, std::string_view text, const NoteQueryAsk& ask);
// Whether a text may have any.
bool note_mistakes_may(std::string_view text, std::string_view inner);

// The types each folder's Properties.md gives.
std::vector<NotePropTypes> note_types_of(NotesAll* db, const NoteFolders& folders, const std::map<std::string, std::string>* unsaved);

}  // namespace blit

#pragma once
// The indexes of all the folders of notes open (notesdb.hpp, one for each),
// asked as one: what each finds put together, every note by its place
// (notefolders.hpp). What is asked about a note (what links to it, what
// says its name) keeps to what its folder may see; what the user asks
// (words, tags, tasks) is of every folder. It waits for the disk, as they
// do: notesindex.hpp gives it to a worker.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "notefolders.hpp"
#include "notesdb.hpp"

namespace blit {

class NotesAll {
public:
    // (dbs: one for each folder, null for one that cannot be opened.)
    NotesAll(const NoteFolders& folders, const std::vector<NotesDb*>& dbs);

    const NoteFolders& folders() const { return folders_; }
    // As NotesDb's, of the folders whose name has q's folder:TEXT: the best
    // of each in turn, or, with no words asked for, those changed last.
    bool find(const NotesQuery& q, size_t most_notes, std::vector<NoteHit>* hits);
    std::vector<NoteInfo> notes();
    std::vector<NoteTagUse> tags();
    // Those of the folders that the folder `from` may link to: the notes a
    // query in it finds, their properties, and what they have for one.
    bool records(const NotesQuery& q, const std::vector<std::string>& props, bool tags, size_t from, std::vector<NoteRecord>* out);
    std::vector<NotePropUse> props(size_t from);
    std::vector<NotePropUse> prop_values(const std::string& prop, size_t from, size_t most);
    std::vector<NoteTaskIn> tasks(bool open_only);  // (by folder, each's by due day)
    void each_link(const std::function<void(const std::string& path, const NoteLink& link)>& each);
    std::vector<NoteTagAt> tags_at();
    std::vector<NoteCardIn> cards();
    std::vector<NoteCoded> coded();
    void each_pdf_link(const std::function<void(const std::string& path, i64 modified, const NoteLink& link)>& each);
    void code_links(const std::function<void(const std::string& path, u32 line, const CodeNotePlace& to)>& each);
    void each_text(const std::function<bool(const std::string& path, std::string_view text, i64 size)>& each);
    std::string text(const std::string& path);
    // Of the folders that may link to the note, where its own may link to them.
    std::vector<NoteHit> links_to(const std::string& path, const NoteNames& names);
    std::vector<NoteHit> mentions(const std::string& path, const NoteNames& names, size_t most, bool* more);
    // The notes about a place, as NotesDb's: about a file every folder's,
    // about a note those of the folders links_to asks.
    bool here(const NotePlace& place, const NoteNames& names, std::vector<NoteHere>* out);

private:
    struct One {
        size_t folder = 0;
        NotesDb* db = nullptr;
    };
    bool both(const std::string& path, size_t folder) const;  // whether the note's folder and that one may link to each other
    NoteFolders folders_;
    std::vector<One> of_;
};

}  // namespace blit

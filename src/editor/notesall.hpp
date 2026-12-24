#pragma once
// The indexes of all the folders of notes open (notesdb.hpp, one for each),
// asked as one: what each finds put together, every note by its place
// (notefolders.hpp). What is asked about a note (what links to it, what
// says its name) keeps to what its folder may see; what the user asks
// (words, tags, tasks) is of every folder. It waits for the disk, as they
// do: notesindex.hpp gives it to a worker.
#include <functional>
#include <string>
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
    std::vector<NoteTaskIn> tasks(bool open_only);  // (by folder, each's by due day)
    void each_link(const std::function<void(const std::string& path, const NoteLink& link)>& each);
    std::vector<NoteTagAt> tags_at();
    // Of the folders that may link to the note, where its own may link to them.
    std::vector<NoteHit> links_to(const std::string& path, const NoteNames& names);
    std::vector<NoteHit> mentions(const std::string& path, const NoteNames& names, size_t most, bool* more);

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

#pragma once
// Notes (appnotes.cpp, over notesindex.hpp): the folder notes.folder
// names, indexed from the first time it is asked for and kept current from
// then on, and "Find in notes…": a feature of its own, through the parts of
// AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class NotesIndex;
struct NoteHit;

class NotesFeature {
public:
    NotesFeature(BufferAccess& docs, Status& status, Workspace& workspace, TaskRunner& tasks);
    ~NotesFeature();
    NotesFeature(const NotesFeature&) = delete;
    NotesFeature& operator=(const NotesFeature&) = delete;

    // "Find in notes…": the lines with every word typed, as they are typed;
    // with nothing typed, the notes changed last. One chosen opens there.
    void find();
    // A file has been saved here: read again at once, if it is a note.
    void saved(const std::string& path);
    // The folder's index (null, and why said, if it has none).
    NotesIndex* index();

    bool busy() const;  // (the tests: something is being read, or asked)
    std::string dump(const std::string& what);

private:
    // The box "Find in notes…" has open: gone once it is shut.
    struct Box {
        std::string typed;
        u64 asked = 0;  // (the last question's number: an answer to another is dropped)
        u64 told = 0;   // (the last answered)
        std::vector<NoteHit> hits;
        std::vector<std::string> rows;
    };
    void ask(const std::shared_ptr<Box>& box);
    void changed();
    std::string folder() const;

    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    std::unique_ptr<NotesIndex> index_;
    std::weak_ptr<Box> box_;
    u64 asked_ = 0;
};

}  // namespace blit

#pragma once
// Notes (appnotes.cpp, over notesindex.hpp): the folder notes.folder
// names, indexed from the first time it is asked for and kept current from
// then on; "Find in notes…", a new note, today's, a link, the open tasks, a
// line captured in Inbox.md, and the Notes window they are opened in (`blit
// --notes`, a blit of its own: App::notes_begin): a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class NotesDb;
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

    // "Open the notes": the Notes window brought to the front, or started;
    // `path` (a note's; "" none) opened in it. In the Notes window itself,
    // opened here.
    void open(const std::string& path = {}, u64 line = 0);
    void make();     // "New note…": its name asked, the note made and opened in the Notes window
    void today();    // "Open today's note", made if it is not there
    void link();     // "Insert a link to a note…", chosen from their names, at the cursor or over what is selected
    void tasks();    // "Show the open tasks in notes…": by due day; one chosen opens there
    void capture();  // "Capture a note…": a line for Inbox.md, with a link to where the cursor is
    // A captured line put at the end of Inbox.md, here (by the Notes window
    // for a code window's): "" or why it could not be.
    std::string captured(const std::string& line);

    // The notes folder (the Notes window's own, else notes.folder's) as a
    // whole path, "~" the home folder.
    std::string folder() const;
    // The same, made if it is not there (the folder it is in must be): ""
    // and *why if it cannot be.
    std::string made_folder(std::string* why) const;

    // A file's path from the notes folder ("": it is not in it).
    std::string inside(const std::string& path) const;
    // Whether this is the Notes window.
    bool own_window() const { return !workspace_.notes_window().empty(); }
    // The note `file` (from the notes folder) made, if it is not there: its
    // whole path ("" and *why: it could not be; *is_new: it was made now).
    std::string made_note(const std::string& file, std::string* why, bool* is_new = nullptr);
    // Told, on the main thread, when the index says something else.
    std::function<void()> on_changed;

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
    // The index asked, once all there is has been read: `ask` on a worker,
    // what it gives back then run on the main thread.
    void ask_read(std::function<std::function<void()>(NotesDb*)> ask);
    void changed();
    const char* wrong_folder(const std::string& at) const;  // why it cannot be a notes folder (null: it can)
    void open_new(const std::string& file);                 // a note of the folder's: made if it is not there, and opened
    std::string write(const std::string& path, const std::string& text);  // "" or why not
    bool other_windows() const;  // whether this run may talk to the Notes window (not a test's, but at its own socket)

    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    std::unique_ptr<NotesIndex> index_;
    std::weak_ptr<Box> box_;
    mutable std::string real_of_, real_;  // (inside: the notes folder, and with every link in it followed)
    u64 asked_ = 0;
    u64 waiting_ = 0, waits_ = 0;  // (ask_read's last question, still to be answered; how many there have been)
};

}  // namespace blit

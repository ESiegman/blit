#pragma once
// Notes (appnotes.cpp, over notesindex.hpp): the folder notes.folder
// names, and those opened beside it (appnotefolders.cpp: which they are,
// what each is allowed), indexed from the first time they are asked for and
// kept current from then on; "Find in notes…", a new note, a day's, a link,
// the tasks (the Tasks tab: appnotetasks.cpp), a line captured in Inbox.md,
// and the Notes window they are opened in (`blit --notes`, a blit of its
// own: App::notes_begin): a feature of its own, through the parts of
// AppCore it takes. A note is known by its place in the folders
// (notefolders.hpp).
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "notefolders.hpp"
#include "notetasks.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;
struct SDL_MouseButtonEvent;

namespace blit {

class Font;
class NotesAll;
class NotesIndex;
struct NoteStart;
struct Ink;
struct TextBox;

class NotesFeature {
public:
    NotesFeature(BufferAccess& docs, Status& status, Workspace& workspace, TaskRunner& tasks, PanelHost& panels);
    ~NotesFeature();
    NotesFeature(const NotesFeature&) = delete;
    NotesFeature& operator=(const NotesFeature&) = delete;

    // "Find in notes…": the lines with every word typed, as they are typed;
    // with nothing typed, the notes changed last. One chosen opens there.
    void find();
    // A file has been saved here: read again at once, if it is a note.
    void saved(const std::string& path);
    // The folders' index (null, and why said, if there is no notes folder).
    NotesIndex* index();
    NotesIndex* index_there();  // (the same, nothing said)

    // "Open the notes": the Notes window brought to the front, or started;
    // `path` (a note's; "" none) opened in it. In the Notes window itself,
    // opened here.
    void open(const std::string& path = {}, u64 line = 0, u64 col = 0);
    void make(const std::string& from = {});  // "New note…": its name asked, the note made (of the template `from`, if there is one) and opened in the Notes window
    void make_from();  // "New note from a template…": the template chosen first
    void today();      // "Open today's note", made if it is not there
    void day_step(bool after);  // "Open the daily note after" (or before) the one in front, else today's
    void link();     // "Insert a link to a note…", chosen from their names, at the cursor or over what is selected
    void tasks();    // "Show the open tasks in notes…": by due day; one chosen opens there
    void tick_here();  // "Tick the task on this line", or take its tick away; one that repeats goes on to its next day
    void tick(u32 line);  // (that of another line, from 0)
    void capture();  // "Capture a note…": a line for Inbox.md, with a link to where the cursor is
    // One of the notes chosen from their names (`first`, its place, at the
    // top; `footer` said under the list), or a new one's typed: its place and
    // what a [[link]] calls it in the note `in`, of those its folder may
    // link to ("": not in a note; every folder's).
    void choose_note(const std::string& prompt, const std::string& footer, const std::string& first, std::function<void(const std::string& place, const std::string& link)> then, const std::string& in = {});
    // Text put at the end of a note (its place; made if it is not there; "": a line, for Inbox.md), by the Notes window if it is
    // open; `done` told "" or why it could not be.
    void add_entry(const std::string& entry, const std::string& file, std::function<void(const std::string& wrong)> done);
    // The same, here (by the Notes window for a code window's): "" or why not.
    std::string captured(const std::string& line, const std::string& file = {});

    // The notes folder (the Notes window's own, else notes.folder's) as a
    // whole path, "~" the home folder: where new notes, daily ones and
    // captures go.
    std::string folder() const;
    // It and the folders opened beside it, each with what it is allowed: as
    // the list in blit's cache has them now (every window's: read again a
    // second after it was, when asked for).
    const NoteFolders& folders() const;
    std::string whole(const std::string& place) const { return folders().whole(place); }
    // Whether programs may be run for a file (a note's cells, their language
    // servers, a formatter, a notebook): not in a folder of notes that has
    // not been let. `why`: said, where it may not.
    bool may_run(const std::string& path, std::string* why = nullptr) const;
    void folders_choose();  // "Notes folders…": those open, and what one is allowed changed
    void folder_add();      // "Add a folder of notes…": opened beside them, allowed neither to run nor to link
    // Now and then: what the list says (another window may have changed it)
    // put to use: the index, the Files tab, what is on show.
    void folders_check();
    std::function<void(bool stops)> on_folders;  // (told that they, or what one is allowed, have changed; stops: one that ran may not now)
    // The same, made if it is not there (the folder it is in must be): ""
    // and *why if it cannot be.
    std::string made_folder(std::string* why) const;

    // The side panel's Tasks tab (the Notes window's; appnotetasks.cpp): the
    // notes' tasks by when they are due, ticked there in their notes.
    void tasks_shown();  // (made the tab shown: what was ticked before is gone from it)
    void tasks_frame();  // (before each frame, while it is shown: read again if a note, or the day, is another now)
    u64 tasks_gen() const;
    // The notes' tasks (those done too), none of a template's nor of the
    // archive's, those of a note with changes not saved as its tab has them:
    // given to `then` once all the notes there are have been read. False:
    // there is no notes folder.
    bool todos(std::function<void(std::vector<NoteTodo>)> then);
    void look();  // the notes looked through again, as the files are now (once they are read at all)
    // Another number whenever a note open with changes not saved has others.
    u64 unsaved_gen() const;
    // Asked of the Tasks tab's task: moved to another note, or to the archive.
    std::function<void(const std::string& path, const NoteTask& task, bool archive)> on_refile;
    // (name_at: a task put at a row and a column, cut to so many columns, in the panel's own typeface.)
    void tasks_draw(TextBox& box, Font& font, bool focused, const std::function<void(u32, u32, const std::string&, u32, Ink)>& name_at);
    bool tasks_key(const SDL_KeyboardEvent& k);
    void tasks_click(int row, int col, const SDL_MouseButtonEvent& b);
    // A file's place in the notes' folders ("": it is in none of them).
    std::string inside(const std::string& path) const { return folders().place(path); }
    // Where the pictures made for a file go (its whole path): the attachments
    // folder of the notes folder it is in (*wiki: linked by their names),
    // else beside it.
    std::string pictures_folder(const std::string& path, bool* wiki) const;
    // Whether this is the Notes window.
    bool own_window() const { return !workspace_.notes_window().empty(); }
    // The note at `place` made, if it is not there: its whole path ("" and
    // *why: it could not be). It starts from the notes folder's template
    // `from` ("": its own folder's, daily for a day's note, else note), or
    // with its name as its heading where there is no such template; *start:
    // what it was given, if it was made now.
    std::string made_note(const std::string& place, std::string* why, NoteStart* start = nullptr, const std::string& from = {});
    // For the cards (appnotecards.cpp): the notes open with changes not saved,
    // each with its text (by its place); a number that is
    // another once those or the index have changed; a note's text as it is
    // now, in such a tab or its file; and a change to it made there. "", or
    // why it could not be.
    std::map<std::string, std::string> unsaved() const;
    u64 stamp() const { return unsaved_gen() * 31 + changes_; }
    std::string text_now(const std::string& note, std::string* text) const;
    std::string change(const std::string& note, u64 from, u64 to, const std::string& put);

    // Those of these words (names of files) that no note has in its text,
    // once all the notes there are have been read; not called where there is
    // no index.
    void unnamed(std::vector<std::string> words, std::function<void(const std::vector<std::string>&)> then);

    // What such a note starts with (*why: its template cannot be read).
    NoteStart begun(const std::string& place, const std::string& from, std::string* why) const;

    // Told, on the main thread, when the index says something else.
    std::map<const void*, std::function<void()>> on_changed;  // (by whose it is)

    // Goes up as it does.
    u64 changes() const { return changes_; }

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
    void link_part(u64 id, const std::string& place, const std::string& link);
    // The index asked, once all there is has been read: `ask` on a worker,
    // what it gives back then run on the main thread.
    void ask_read(std::function<std::function<void()>(NotesAll*)> ask);
    void changed();
    const char* wrong_folder(const std::string& at) const;  // why it cannot be a notes folder (null: it can)
    void open_new(const std::string& place, const std::string& from = {});  // made_note, and opened
    Doc* open_changed(const std::string& path) const;       // the tab that has a file with changes not saved (null: none)
    std::string write(const std::string& path, const std::string& text);  // "" or why not
    // What the list of folders says of the one at `path` changed, and the
    // list kept ("" or why not). It is put in it first, if it is not there.
    std::string folder_keep(const std::string& path, const std::function<void(NoteFolder*)>& change);
    std::string folder_gone(const std::string& path);  // (taken out of it)
    std::string folders_write(const std::vector<NoteFolder>& all);
    void folder_choose(const NoteFolder& f);
    bool alone() const;  // whether this is the Notes window of another folder than notes.folder's: that alone
    std::string folders_dump() const;
    bool other_windows() const;  // whether this run may talk to the Notes window (not a test's, but at its own socket)

    // The Tasks tab: its tasks as last read (those open, and those ticked
    // there since it was shown), and what is being read.
    // A task that repeats, ticked there: how it was, and as its note says now.
    struct TaskMoved {
        NoteTask now, was;
        NoteTick tick;
        std::string now_key;  // (task_key's, of now)
    };
    struct TaskTab {
        std::vector<NoteTodo> tasks;
        std::vector<NoteTaskLine> lines;
        std::set<std::string> ticked;  // (task_key's: they stay, ticked, until the tab is shown again)
        std::map<std::string, TaskMoved> moved;  // (by task_key's of what it was: they stay as they were, ticked, like those)
        bool on = false, all = false, waiting = false;  // (it has been shown; those done are listed too; those that wait too)
        NoteGroup by = NoteGroup::kDue;
        u64 asked = 0, told = 0, gen = 1;
        u64 changes = 0;               // (the notes open with changes not saved, as they were when asked)
        std::string day;               // (today, when asked)
        std::string chosen;            // (the task chosen: task_key's)
        size_t sel = 0, top = 0;       // (rows of lines)
        u32 body = 0, first = 2;       // (the panel's rows they take, from which)
    };
    void tasks_read();
    void refile(size_t row, bool archive);
    void tasks_lines();
    void tasks_choose(i64 to, int way);
    void tasks_tick(size_t row);
    void tasks_open(size_t row);
    std::string tasks_sum() const;
    std::string tasks_dump() const;
    static NoteTodo moved_row(const TaskMoved& m, const std::string& path, u32 line);
    static std::string ticked_text(const NoteTick& tick, const std::string& today);
    static std::string task_said(const NoteTodo& t);

    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    PanelHost& panels_;
    TaskTab tab_;
    std::unique_ptr<NotesIndex> index_;
    std::weak_ptr<Box> box_;
    struct Folders {
        std::string first, text;       // (what they were made of: the notes folder, the list)
        std::vector<NoteFolder> kept;  // (the list, those not open too)
        NoteFolders open;
        u64 at = 0;                    // (when)
    };
    mutable Folders folders_;
    NoteFolders used_;       // (as folders_check last put them to use)
    u64 checked_ = 0;
    u64 asked_ = 0, changes_ = 0;
    std::atomic<u32> news_ = 0;  // (what the index's threads have said and changed() has not taken yet)
    u64 waiting_ = 0, waits_ = 0;  // (ask_read's last question, still to be answered; how many there have been)
};

}  // namespace blit

#pragma once
// A task or a section of a note moved to another note, or put away in the
// archive, with every link to it (appnotemove.cpp, over noterefile.hpp and
// the index appnotes.hpp keeps); and what changes notes for the time grid:
// one change to files, undone as one. A feature of its own, through the
// parts of AppCore it takes.
#include <optional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "lspaccess.hpp"
#include "notemd.hpp"
#include "noterefile.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class NotesFeature;

class NoteMoveFeature {
public:
    NoteMoveFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, LspAccess& code, SessionAccess& session);
    ~NoteMoveFeature();
    NoteMoveFeature(const NoteMoveFeature&) = delete;
    NoteMoveFeature& operator=(const NoteMoveFeature&) = delete;

    // "Move the task or section to another note…" and "Archive the task or
    // section": the task on the cursor's line, else the section it is in.
    void here(bool archive);
    // A task of a note (its path from the notes folder), as it was read.
    void task(const std::string& path, const NoteTask& task, bool archive);

    // A note's text as it is now: its tab's, else the file's ("": *why).
    bool text(const std::string& path, std::string* out, std::string* why);
    // Notes changed as one change to files, `what` it is called; the files
    // read into the index again. False, and the user told: none was.
    bool change(const std::vector<NoteTextEdits>& notes, const std::string& what, const std::string& made = {});

    bool busy() const { return under_way_ > 0; }  // (the tests)

private:
    struct Ask;
    void choose(const std::shared_ptr<Ask>& ask);
    void choose_under(const std::shared_ptr<Ask>& ask);
    void go(const std::shared_ptr<Ask>& ask);
    void made(const std::shared_ptr<Ask>& ask, const NoteNames& names, std::vector<std::string> with);

    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    LspAccess& code_;
    SessionAccess& session_;
    u32 under_way_ = 0;  // (questions not answered yet)
};

}  // namespace blit

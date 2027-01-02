#pragma once
// "Import a Jupyter notebook as a note…" and "Export the note as a Jupyter
// notebook…" (appnotenotebook.cpp, over notebooknote.hpp): the notebook in
// front, or one chosen, made a note of the notes folder with its pictures
// and the notebook itself in the attachments; a note made a notebook where
// it is asked for. Read, made and written on a worker.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "bufferaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class NotesFeature;

class NoteNotebookFeature {
public:
    NoteNotebookFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace, WriteAccess& writes)
        : notes_(notes), docs_(docs), status_(status), tasks_(tasks), workspace_(workspace), writes_(writes) {}

    void take_in();   // the notebook in front, or one asked for
    void give_out();  // the note in front
    bool busy() const { return under_way_; }  // (the tests)

private:
    struct Work;
    void take_in(const std::string& path);
    void give_out(const std::shared_ptr<Work>& w);
    void write(const std::shared_ptr<Work>& w);
    void on_worker(bool far, std::function<std::function<void()>(std::stop_token)> work);

    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    WriteAccess& writes_;
    bool under_way_ = false;
};

}  // namespace blit

#pragma once
// The side panel's Notes tab: the notes about where the cursor is (the file
// in front, code or a PDF or a note, and the definition or the page there),
// each under why it is listed, asked again as the cursor comes to rest
// elsewhere (noteshere.hpp has the rules, notesdb.hpp the notes); and a note
// taken off that list. A feature of its own, through the parts of AppCore
// it takes.
#include <array>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "noteshere.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;
struct SDL_MouseButtonEvent;

namespace blit {

class NotesFeature;
struct TextBox;

class NotesHereFeature {
public:
    NotesHereFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace, InputAccess& input, PanelHost& panels, FrameAccess& frame);
    ~NotesHereFeature();
    NotesHereFeature(const NotesHereFeature&) = delete;
    NotesHereFeature& operator=(const NotesHereFeature&) = delete;

    // Before each frame the tab is on show: where the cursor is, looked at;
    // another number whenever the rows are others.
    u64 gen();
    void draw(TextBox& box, bool focused);
    bool key(const SDL_KeyboardEvent& k);
    void click(int row, const SDL_MouseButtonEvent& b);
    void wheel(float dy);
    // When the cursor has been at rest long enough to ask (ms; -1: nothing is to be asked); asked, if it has.
    int wait_ms() const;
    void tick();
    // A file or folder renamed: what is hidden for it stays hidden.
    void renamed(const std::string& from, const std::string& to);

    bool busy() const { return under_way_ || due_ns_; }  // (the tests)
    std::string dump() const;                            // (the tests: the rows, as words)

private:
    struct Read;  // (what the front file's text says of it, kept while it is the same)
    NotePlace place_now(const Doc& d, const std::string& path);
    void ask();
    void rows_make();
    void open_row();
    void fold(int open);  // (1 open, 0 shut, -1 the other way)
    void hide(bool everywhere);

    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    InputAccess& input_;
    PanelHost& panels_;
    FrameAccess& frame_;
    std::array<u64, 6> seen_{};  // (the document, its text, its colours, the cursor or page, and the index, as last looked at)
    NotePlace want_, place_;     // where the cursor is; what the list is of
    u64 want_doc_ = 0;
    std::shared_ptr<const Read> read_;
    std::vector<NoteHere> found_;
    NoteHidden hidden_;
    u64 hidden_gen_ = 0;
    std::set<std::string> folded_;
    std::vector<NoteHereRow> rows_;
    u32 sel_ = 0, top_ = 0, body_ = 0;
    bool to_sel_ = false;  // (the row chosen to be in view)
    bool known_ = false, under_way_ = false, no_folder_ = false;
    u64 due_ns_ = 0, gen_ = 1;
};

}  // namespace blit

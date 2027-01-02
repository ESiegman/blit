#pragma once
// Local history (apphistory.cpp, over history.hpp): a file's text kept at each
// save and while it is typed in; and the file's past as one list by time
// (filepast.hpp: what was kept, its undo states and its discarded recovered
// text), each tried out as a diff against the text now and put back: a
// feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct HistoryDocked;
struct HistoryWork;
struct PastText;
struct PastWork;
struct HistoryView;

class HistoryFeature {
public:
    HistoryFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python,
                   FrameAccess& frame, LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), python_(python), frame_(frame), layout_(layout),
          input_(input) {}
    std::string folder(const Doc& d) const;  // where a file's versions are kept
    u64 written() const;                     // versions written to the local history so far, this session
    // (The first save this session, or one over what another program wrote
    // (over): the text on disk kept first.)
    void before_save(Doc& d, bool over = false);
    // (Another machine's file written over a text there that was not read
    // here: that text, then what was written.)
    void saved_over(Doc& d, std::string was, std::string now);
    void saved(Doc& d, bool by_itself = false);  // (a version kept; saved by itself, editor.autosave: as often as while typing)
    void tick();                             // (each frame: typed in for a while, a version kept)
    void show();                             // "Show the file's local history"
    // A document's past, the newest first; and one of its texts (false: it
    // cannot be read, or is not there any more).
    std::vector<PastText> past(Doc& d);
    bool past_read(const Doc& d, const PastText& t, std::string* text) const;

    // The docked History (appright.cpp): its list follows a document while it
    // is on show, each frame (null: it is not, or what is in front has no
    // text of its own), made again on a thread a little after an edit and
    // when a version is written. docked_serial() changes as the list does.
    void docked_tick(Doc* d);
    const std::vector<PastText>& docked() const;
    u64 docked_doc() const;
    u64 docked_serial() const;
    void docked_shown(size_t from, size_t to);  // (the rows drawn: their lines are counted)
    int docked_wait_ms() const;
    // A row's diff in the tab beside the file, or its text put back.
    void compare(u64 doc, const std::vector<PastText>& rows, int i);
    void restore(u64 doc, const std::vector<PastText>& rows, int i);
    std::string dump();  // (tests) the versions kept of the file in front, once the docked list has them too

    std::string discarded;  // where discarded recovered texts are kept ("": nowhere)

private:
    bool wanted(const Doc& d) const;
    void keep_doc(Doc& d, bool saved, std::string text);
    void try_version(int i);
    void close_tab();
    void put_back(int i);
    std::shared_ptr<PastWork> past_work(Doc& d) const;
    void past_counts(Doc& d, const std::vector<PastText>& rows, size_t from, size_t to, std::function<void(const std::vector<size_t>& which, std::vector<PastText> counted)> then);
    void count_listed();
    bool docked_settled() const;

    BufferAccess& docs_;

    PanelHost& panels_;

    TaskRunner& tasks_;

    Status& status_;

    Workspace& workspace_;

    PythonAccess& python_;

    FrameAccess& frame_;

    LayoutAccess& layout_;

    InputAccess& input_;
    std::shared_ptr<HistoryWork> work_;
    std::shared_ptr<HistoryView> view_;
    std::shared_ptr<HistoryDocked> docked_;
    u64 docked_serial_ = 0;
};

}  // namespace blit

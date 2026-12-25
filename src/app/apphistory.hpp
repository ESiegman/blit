#pragma once
// Local history (apphistory.cpp, over history.hpp): a file's text kept at each
// save and while it is typed in, listed, tried out as a diff against the text
// now and put back: a feature of its own, through the parts of AppCore it
// takes.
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

struct HistoryEntry;
struct HistoryWork;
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
    // From the docked History (appright.cpp): a version's diff in the tab
    // beside the file, or the version put back.
    void compare(u64 doc, const std::vector<HistoryEntry>& entries, int i);
    void restore(u64 doc, const std::vector<HistoryEntry>& entries, int i);
    std::string dump();  // (tests) the versions kept of the file in front

private:
    bool wanted(const Doc& d) const;
    void keep_doc(Doc& d, bool saved, std::string text);
    void try_version(int i);
    void close_tab();
    void put_back(int i);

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
};

}  // namespace blit

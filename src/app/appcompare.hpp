#pragma once
// "Compare two folders…" and git difftool -d's two folders: diff -rq over them
// in a tab, and files copied from one to the other (appcompare.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct FolderCompare;  // a folder compare's tab

class FolderCompareFeature {
public:
    FolderCompareFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, ViewAccess& views, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), views_(views), session_(session) {}
    void ask();  // "Compare two folders…": the first folder, then the second
    u64 compare(const std::string& a, const std::string& b);  // (its tab's number)
    bool key(const SDL_KeyboardEvent& k);  // Enter: the files compared, or the one opened; b, a: the row's file copied to B, to A; r: run again
    std::string dump(const std::string& what = {});

private:
    // What the row is of put on the other side too, on a worker, and how that went.
    struct Copy;
    void copy(u64 tab, FolderCompare& fc, size_t row, bool to_b);
    void copy_new(const Copy& c);
    void copied(const Copy& c);
    void fill(Doc& d, i64 at = -1);  // (at: the line the cursor goes to; -1: where it was)
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    ViewAccess& views_;
    SessionAccess& session_;
    std::map<u64, std::shared_ptr<FolderCompare>> cmps_;
};

}  // namespace blit

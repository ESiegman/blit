#pragma once
// "Compare two folders…" and git difftool -d's two folders: diff -rq over them
// in a tab (appcompare.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct FolderCompare;  // a folder compare's tab

class FolderCompareFeature {
public:
    FolderCompareFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), views_(views) {}
    void ask();  // "Compare two folders…": the first folder, then the second
    u64 compare(const std::string& a, const std::string& b);  // (its tab's number)
    bool key(const SDL_KeyboardEvent& k);  // Enter: the files compared, or the one opened; r: run again
    std::string dump();

private:
    void fill(Doc& d);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    ViewAccess& views_;
    std::map<u64, std::shared_ptr<FolderCompare>> cmps_;
};

}  // namespace blit

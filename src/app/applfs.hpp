#pragma once
// "Fetch the Git LFS file", "Fetch the Git LFS files" and "Lock the file
// (Git LFS)" (applfs.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class LfsFeature {
public:
    LfsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void fetch(bool all);
    void lock(bool lock);
    void show();

private:
    bool where(std::string* root, std::string* rel);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

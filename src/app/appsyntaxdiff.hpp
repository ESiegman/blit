#pragma once
// "Git: Compare the file by its syntax with a commit…" (appsyntaxdiff.cpp):
// a feature of its own, through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct SynChange;

class SyntaxDiffFeature {
public:
    SyntaxDiffFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, GitAccess& repo, TaskRunner& tasks)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), repo_(repo), tasks_(tasks) {}
    void pick();  // the file in front against a commit's version, by its syntax

private:
    void show(const std::string& full, const std::string& rev);
    void report(const std::string& rel, const std::string& rev, const std::string& root, const std::vector<SynChange>& rows);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    TaskRunner& tasks_;
};

}  // namespace blit

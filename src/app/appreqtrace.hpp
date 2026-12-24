#pragma once
// "Show the requirements and their tests", "Go to the requirement named
// here" and "Show the code that cites this requirement" (appreqtrace.cpp,
// over reqtrace.hpp and the notes' index): a feature of its own, through
// the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class NotesFeature;
struct ReqTrace;

class ReqTraceFeature {
public:
    ReqTraceFeature(NotesFeature& notes, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, ViewAccess& views)
        : notes_(notes), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), views_(views) {}
    void show();
    void go();
    void cited();
    void saved(const std::string& path);  // (the report on show made again)
    bool busy() const { return under_way_ > 0; }  // (the tests)

private:
    std::string project(std::string* why) const;
    void gather(const std::string& root, std::function<void(const ReqTrace&)> then);
    void read(const std::string& root, std::vector<struct Requirement> written, std::function<void(const ReqTrace&)> then);
    std::string named_here() const;
    std::string none_said(const std::string& root) const;

    NotesFeature& notes_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    ViewAccess& views_;
    std::string shown_, shown_root_;  // the report last shown, and its project
    bool again_ = false;              // (it is being made again; once more after that)
    bool more_ = false;
    u32 under_way_ = 0;
};

}  // namespace blit

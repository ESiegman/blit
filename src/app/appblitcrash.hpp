#pragma once
// (appblitcrash.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "bufferaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class OwnCrashFeature {
public:
    OwnCrashFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace) : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace) {}
    void start();
    void offer();
    bool busy() const { return naming_; }  // (a report's frames being named)

private:
    void open(const std::string& path);
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    bool naming_ = false;
};

}  // namespace blit

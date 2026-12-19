#pragma once
// (appblitcrash.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "bufferaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class OwnCrashFeature {
public:
    OwnCrashFeature(BufferAccess& docs, Status& status, Workspace& workspace) : docs_(docs), status_(status), workspace_(workspace) {}
    void start();
    void offer();

private:
    void open(const std::string& path);
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

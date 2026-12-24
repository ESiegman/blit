#pragma once
// "Open a throwaway container…" and "Close the throwaway container"
// (appthrowaway.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class ThrowawayFeature {
public:
    ThrowawayFeature(BufferAccess& docs, LayoutAccess& layout, TaskRunner& tasks, Status& status, Workspace& workspace, SessionAccess& session)
        : docs_(docs), layout_(layout), tasks_(tasks), status_(status), workspace_(workspace), session_(session) {}
    void open();
    void close();
    std::string dump() const;  // (the tests': each there is, "NAME IMAGE")

private:
    struct Container;
    void start(const std::string& engine, const std::string& image);
    BufferAccess& docs_;
    LayoutAccess& layout_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    SessionAccess& session_;
    std::vector<std::shared_ptr<Container>> open_;  // the last made last
    bool starting_ = false;
};

}  // namespace blit

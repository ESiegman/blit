#pragma once
// One blit takes the files (appinstance.cpp, over instance.hpp): those a
// later `blit` hands over, EDITOR's in a terminal on another machine, a
// notification clicked, and `blit` on the PATH: a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <mutex>
#include <memory>
#include <vector>

#include "bufferaccess.hpp"
#include "instance.hpp"
#include "layoutaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class InstanceFeature {
public:
    InstanceFeature(BufferAccess& docs, Status& status, Workspace& workspace, LayoutAccess& layout, SessionAccess& session, ViewAccess& views)
        : docs_(docs), status_(status), workspace_(workspace), layout_(layout), session_(session), views_(views) {}
    ~InstanceFeature();  // (a notification clicked from now on is heard by no one)
    // Listening for a later `blit` (a window's blit, or the tests' socket),
    // at `socket` (the Notes window's own, from before it has a window; "":
    // the program's). False if another blit has it.
    bool start(const std::string& socket = {});
    std::function<std::string(const std::string& line, const std::string& note)> on_capture;  // a line for Inbox.md ("" note) or text for a note: why it could not be kept, "" if it was
    void stop();          // and no longer: those waiting on their tabs are told
    void remote_edits();  // EDITOR on another machine's, and a notification clicked, taken in
    void take();          // (Wake::kInstance) the files handed over are opened
    void check_waits();   // the askers whose tabs have all closed are told
    bool waiting() const { return !waits_.empty(); }  // some asker waits for its tabs to close
    bool edits_opened();  // (the tests: all handed over opened, and some asker waiting)
    void install_command();  // `blit` on the PATH: a link to this program

private:
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    LayoutAccess& layout_;
    SessionAccess& session_;
    ViewAccess& views_;
    std::mutex mu_;
    std::vector<InstanceAsk> in_;     // handed over, not opened yet (under mu_)
    std::vector<InstanceAsk> waits_;  // opened; their askers wait for the tabs to close
    std::unique_ptr<InstanceServer> server_;  // (declared after what it fills, so it goes first)
};

}  // namespace blit

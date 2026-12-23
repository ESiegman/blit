#pragma once
// Software for the processor in an FPGA design (softproj.hpp makes it):
// a project made from the design's hardware handoff, brought up to date with
// a newer one, the handoff shown, and the FPGA programmed, the program loaded
// and debugged in one step. A feature of its own, through the parts of
// AppCore it takes.
#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class HandoffFeature {
public:
    HandoffFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, InputAccess& input, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), input_(input), session_(session) {}
    void make();    // "Make software for a hardware handoff..."
    void update();  // "Update the software from its hardware handoff"
    void show();    // "Show the hardware handoff"
    void debug();   // "Program the FPGA, load the program and debug it"
    bool busy() const { return busy_ > 0; }  // (the tests)

private:
    struct Work;
    // A handoff chosen by the user: one under the folder, or any file.
    void pick(const std::string& what, std::function<void(const std::string& path)> then);
    // The project of the file in front, else the folder's (asked which, of several).
    void project(std::function<void(const std::string& dir)> then);
    void make_in(const std::string& handoff, const std::string& core, const std::string& dir);
    // The project in `dir` made as the handoff says (new, or brought up to
    // date), off the UI thread, then `then` (false: it was not, or the
    // user's own code names what is gone).
    void run(std::shared_ptr<Work> w, std::function<void(bool)> then);
    bool finish(Work& w);
    void job(std::function<std::function<void()>()> work);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    InputAccess& input_;
    SessionAccess& session_;
    bool making_ = false;
    int busy_ = 0;
};

}  // namespace blit

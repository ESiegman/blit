#pragma once
// "Find the first step whose result changes" (appstepcheck.cpp, over
// stepcheck.hpp): a command run again and again, on this machine or the
// project's, each GPU kernel's results set beside the first run's, and the
// first that differs shown with its values and its place. A feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FeedRun;
struct StepsAsk;
struct StepsReport;

class StepCheckFeature {
public:
    StepCheckFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build);
    ~StepCheckFeature();
    void find();  // the command and how many runs asked, then run
    void stop();
    void show();  // the report's tab
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump() const;  // (the tests: the tab's text)

private:
    struct Data;
    void begin(const std::string& root, const StepsAsk& ask);
    void rerun(const FeedRun& r);  // (one of Recent runs)
    void take(StepsReport report);
    void fill();
    void compare(size_t buffer);  // a changed buffer's two contents, value by value
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit

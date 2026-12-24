#pragma once
// The "MATLAB jobs" tab ("Show MATLAB's parallel pool and batch jobs"): the
// pool blit's MATLAB has, started and stopped, each worker's load and what
// it is on, and a cluster profile's batch jobs: a file sent as one, how each
// went, what it printed, its results, and a failed task's line
// (matlabparallel.hpp). A feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct MlRunFile;
struct MlTask;

class MatlabJobsFeature {
public:
    MatlabJobsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, InputAccess& input, MatlabAccess& matlab);
    ~MatlabJobsFeature();
    void open();                           // "Show MATLAB's parallel pool and batch jobs"
    void pool();                           // "Start or stop MATLAB's parallel pool…"
    void send();                           // "Send the MATLAB file as a batch job…"
    bool key(const SDL_KeyboardEvent& k);  // Enter, c, o, x, d, b, s, p, r
    void tick();                           // (asked again now and then: the tab on show, or a job of its going on)
    int wait_ms() const;                   // (until then, -1 never)
    std::string dump() const;              // (the tests: the tab's lines, joined by |)

private:
    struct Ui;
    enum class Do : u8;
    void look(std::function<void()> then = {});
    void answered(const std::string& json, const std::string& why);
    void look_at_workers();
    bool followed() const;
    u64 every_ns() const;
    void fill();
    void act();
    void ask(i64 job, Do what);
    void results(const std::string& path);
    void printed(i64 job, const std::string& name, const std::string& text);
    void go_to_error(const MlTask& t);
    void profile_pick(const std::string& prompt, bool for_jobs, std::function<void(const std::string&)> chosen);
    void send_file(const std::string& file, const std::string& source);
    void send_with(const MlRunFile& f, const std::string& source, const std::string& profile);
    void send_now(const MlRunFile& f, const std::string& profile, const std::string& workers, const std::string& inputs);
    void failed(const std::string& what, const std::string& why);
    std::string here(const std::string& path) const;  // a path as blit's MATLAB names it, as blit does (another machine's)
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    InputAccess& input_;
    MatlabAccess& matlab_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit

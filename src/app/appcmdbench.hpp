#pragma once
// "Benchmark commands…", "Benchmark the same commands again" and "Show the
// last benchmark of commands" (appcmdbench.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct BenchAt;

class CmdBenchFeature {
public:
    CmdBenchFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build);
    ~CmdBenchFeature();
    void ask();
    void again();
    void show_last();
    // A task's run has ended well: true if it was a benchmark of this
    // feature's, whose results are then kept and shown.
    bool ended(const std::string& dir, const std::string& name, const std::string& cmd);

private:
    struct Going;
    bool root(std::string* dir);
    void ask_next(std::vector<std::string> commands);
    void show(const std::string& root, const std::string& page);
    void start(const std::string& root, std::vector<std::string> commands);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::vector<Going> going_;  // the runs started, until they end well
    u32 started_ = 0;
};

}  // namespace blit

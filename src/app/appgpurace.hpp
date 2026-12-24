#pragma once
// "Find races between the CPU and the GPU" (appgpurace.cpp, over
// gpurace.hpp): the program built again with a checker in it and run, in a
// terminal tab on the project's machine, and what it found in the Problems
// tab, both places of each race with the wait that is missing, and on a
// page. A feature of its own, through the parts of AppCore it takes.
#include <map>
#include <memory>
#include <string>

#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct GpuRacePlan;
struct GpuRaceReport;

class GpuRaceFeature {
public:
    GpuRaceFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build);
    ~GpuRaceFeature();
    void find(bool choose);  // "Find races between the CPU and the GPU", and "…with…": the checker chosen
    void show();             // the last report's page
    void open_pick();        // "Open a report of races between the CPU and the GPU…"

private:
    struct Where;
    void begin(const std::string& checker);
    void planned(const Where& w, GpuRacePlan plan);
    void start(const Where& w, const GpuRacePlan& plan);
    void ended(const Where& w, const std::string& checker);
    void read(const Where& w, const std::string& path, bool own);
    void take(const GpuRaceReport& r, const std::string& page, const std::string& markdown);
    void work(const std::string& root, std::function<std::function<void()>()> job);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::shared_ptr<bool> here_ = std::make_shared<bool>(true);  // (gone with the feature: what comes late is dropped)
    bool busy_ = false;
    std::string page_, markdown_;                // the last report's page: its file, its text
    std::map<std::string, std::string> builds_;  // the command each folder's program is built with, as it was typed
};

}  // namespace blit

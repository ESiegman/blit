#pragma once
#include <string>
#include <vector>

// "Fuzz a target…" and "Debug a fuzzing crash…" (applibfuzz.cpp): a feature of
// its own, through the parts of AppCore it takes.
#include "debugaccess.hpp"
#include "libfuzz.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class LibFuzzFeature {
public:
    LibFuzzFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), debug_(debug) {}
    void pick();   // "Fuzz a target…": the build's fuzz targets, the one picked fuzzed
    void debug();  // "Debug a fuzzing crash…": the target run on a crash's input in the debugger

private:
    struct Target {
        std::string path, shown;  // (its whole path, and from the project's folder)
        FuzzKind kind;
    };
    void choose(const std::string& root, const std::vector<Target>& found);
    void ask_seconds(const std::string& root, const Target& target, const std::string& typed);
    void run(const Target& target, const std::string& root, int seconds);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
    std::string fuzz_seconds_ = "600";
};

}  // namespace blit

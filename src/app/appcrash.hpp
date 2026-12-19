#pragma once
// What crash dumps in a task's or a run's output are decoded with
// (appcrash.cpp, over crashscan.hpp): the ELF of the run configuration's
// board, else the newest the build made, and the program's own panic
// formats: a feature of its own, through the parts of AppCore it takes.
#include <string>

#include "buildaccess.hpp"
#include "crashscan.hpp"
#include "workspace.hpp"

namespace blit {

class CrashFeature {
public:
    CrashFeature(Workspace& workspace, BuildAccess& build) : workspace_(workspace), build_(build) {}
    CrashOptions options(const BuildTask* task, const std::string& cmd);
    CrashOptions options_of(const BuildTask* config);  // (that run configuration's alone; none: the newest ELF, no patterns)

private:
    Workspace& workspace_;
    BuildAccess& build_;
};

}  // namespace blit

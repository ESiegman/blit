#pragma once
// What crash dumps in a task's or a run's output are decoded with
// (appcrash.cpp, over crashscan.hpp): the ELF of the run configuration's
// board, else the newest the build made, and the program's own panic
// formats: a feature of its own, through AppCore.
#include <string>

#include "appcore.hpp"
#include "crashscan.hpp"

namespace blit {

class CrashFeature {
public:
    explicit CrashFeature(AppCore& core) : core_(core) {}
    CrashOptions options(const BuildTask* task, const std::string& cmd);
    CrashOptions options_of(const BuildTask* config);  // (that run configuration's alone; none: the newest ELF, no patterns)

private:
    AppCore& core_;
};

}  // namespace blit

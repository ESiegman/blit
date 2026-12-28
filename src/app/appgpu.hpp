#pragma once
// "Open a GPU dump…", "Dump the GPU's waves" and "Show the GPU machine's
// report" (appgpu.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct GpuDumpWave;

// A shell line for the machine a project's folder is on, with the project's
// environment and ROCm's programs found: rocminfo, amd-smi, hipify.
std::vector<std::string> project_gpu_sh(const std::string& root, const std::string& script, std::vector<std::string> args = {});

class GpuDumpFeature {
public:
    GpuDumpFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                   DebugAccess& debug)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug) {}
    ~GpuDumpFeature();
    void tick();  // (the word's next look is due)
    std::string word();  // (the status bar's "GPU 80% 1/20 GB", with gpu.status)
    bool asking() const;  // (the driver's files being read for the word: the tests' gpuwait)
    void dump_pick();  // "Open a GPU dump…"
    // Whose dump: a file picked; a failed run's, if it wrote one; one of a run
    // that ended well all the same (only a fault's); the one just asked of a running program.
    enum class DumpOf { kFile, kFailed, kPassed, kRunning };
    void dump_open(const std::string& path, DumpOf of = DumpOf::kFile);
    bool dump_key(const SDL_KeyboardEvent& k);
    void dump_after(const std::string& dir, const std::string& file, DumpOf of);
    void dump_waves();
    void hipify_output(u64 term);
    void report();

private:
    bool live();
    void dump_show(const std::string& path, const std::vector<GpuDumpWave>& waves, bool cut);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    std::shared_ptr<struct GpuUi> stat_;
    u32 timer_ = 0;  // the next look's (SDL_TimerID)
};

}  // namespace blit

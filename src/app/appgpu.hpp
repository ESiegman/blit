#pragma once
// "Open a GPU dump…", "Dump the GPU's waves" and "Show the GPU machine's
// report" (appgpu.cpp): a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

class GpuDumpFeature {
public:
    explicit GpuDumpFeature(AppCore& core) : core_(core) {}
    std::string word();  // (the status bar's "GPU 80% 1/20 GB", with gpu.status)
    bool asking() const;  // (the driver's files being read for the word: the tests' gpuwait)
    void dump_pick();  // "Open a GPU dump…"
    void dump_open(const std::string& path, bool quiet = false);
    bool dump_key(const SDL_KeyboardEvent& k);
    void dump_after(const std::string& dir, const std::string& file, bool quiet = true);
    void dump_waves();
    void hipify_output(u64 term);
    void report();

private:
    bool live();
    void tick();
    AppCore& core_;
    std::shared_ptr<struct GpuUi> stat_;
};

}  // namespace blit

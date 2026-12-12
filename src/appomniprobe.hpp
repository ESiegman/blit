#pragma once
// "Check the GPU kernels' memory accesses (Omniprobe)…" and "Open an
// Omniprobe report of the GPU's memory accesses…" (appomniprobe.cpp): a
// feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class OmniprobeFeature {
public:
    explicit OmniprobeFeature(AppCore& core) : core_(core) {}
    void check();
    void ended(const std::string& dir, const std::string& name, int status);
    void open_pick();

private:
    void run(const std::string& command, const std::string& cwd);
    void open(const std::string& path);
    AppCore& core_;
};

}  // namespace blit

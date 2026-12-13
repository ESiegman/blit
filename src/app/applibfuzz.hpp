#pragma once
// "Fuzz a target…" and "Debug a fuzzing crash…" (applibfuzz.cpp): a feature
// of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class LibFuzzFeature {
public:
    explicit LibFuzzFeature(AppCore& core) : core_(core) {}
    void pick();   // "Fuzz a target…": the build's fuzz targets, the one picked fuzzed
    void debug();  // "Debug a fuzzing crash…": the target run on a crash's input in the debugger

private:
    void run(const std::string& bin, const std::string& root, int seconds);
    AppCore& core_;
    std::string fuzz_seconds_ = "600";
};

}  // namespace blit

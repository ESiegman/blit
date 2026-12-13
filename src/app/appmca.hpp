#pragma once
// "Analyze the throughput of the selected instructions (llvm-mca)"
// (appmca.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class McaFeature {
public:
    explicit McaFeature(AppCore& core) : core_(core) {}
    void analyze();  // "Analyze the throughput of the selected instructions (llvm-mca)"

private:
    AppCore& core_;
    std::string said_;  // (what its last report came to)
};

}  // namespace blit

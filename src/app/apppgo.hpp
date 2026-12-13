#pragma once
// (apppgo.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class PgoFeature {
public:
    explicit PgoFeature(AppCore& core) : core_(core) {}
    void run();              // PGO and BOLT for the run configuration's program  // (none: all of them; coverage: and what lines they ran)

private:
    AppCore& core_;
};

}  // namespace blit

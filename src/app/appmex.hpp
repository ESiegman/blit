#pragma once
// "Debug the MEX file in MATLAB" (appmex.cpp): a feature of its own,
// through AppCore.
#include "appcore.hpp"

namespace blit {

class MexFeature {
public:
    explicit MexFeature(AppCore& core) : core_(core) {}
    void debug();  // "Debug the MEX file in MATLAB"

private:
    AppCore& core_;
};

}  // namespace blit

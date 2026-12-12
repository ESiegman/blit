#pragma once
// "Show the C++ module graph" and "Go to the imported module"
// (appcxxmodules.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class CxxModulesFeature {
public:
    explicit CxxModulesFeature(AppCore& core) : core_(core) {}
    void show();     // the C++20 module graph
    void go();        // the interface the import at the cursor names

private:
    AppCore& core_;
};

}  // namespace blit

#pragma once
// "Show a Python program's asyncio tasks…" (apppyasync.cpp): a feature of
// its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class PyAsyncFeature {
public:
    explicit PyAsyncFeature(AppCore& core) : core_(core) {}
    void show();  // a running Python program's asyncio tasks

private:
    AppCore& core_;
};

}  // namespace blit

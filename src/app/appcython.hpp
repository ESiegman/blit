#pragma once
// "Annotate the Cython file (cython -a)" (appcython.cpp): a feature of its
// own, through AppCore.
#include "appcore.hpp"

namespace blit {

class CythonFeature {
public:
    explicit CythonFeature(AppCore& core) : core_(core) {}
    void annotate();  // cython -a on the file in front: its lines that call into Python

private:
    AppCore& core_;
    u64 problems_ = 0;
};

}  // namespace blit

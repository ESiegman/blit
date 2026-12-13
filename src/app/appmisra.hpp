#pragma once
// "Check the code against MISRA C (cppcheck)" (appmisra.cpp): a feature of
// its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class MisraFeature {
public:
    explicit MisraFeature(AppCore& core) : core_(core) {}
    void check();  // cppcheck's misra addon over the project, the findings by rule after

private:
    AppCore& core_;
};

}  // namespace blit

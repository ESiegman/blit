#pragma once
// "Show the TODOs" (apptodos.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class TodosFeature {
public:
    explicit TodosFeature(AppCore& core) : core_(core) {}
    void show();

private:
    AppCore& core_;
};

}  // namespace blit

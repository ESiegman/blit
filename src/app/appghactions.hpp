#pragma once
// "CI: Check the workflows (actionlint)" and "CI: Run a workflow's job here
// (act)…" (appghactions.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class GhActionsFeature {
public:
    explicit GhActionsFeature(AppCore& core) : core_(core) {}
    void check();    // actionlint
    void run_job();  // a workflow's job run here by act

private:
    AppCore& core_;
};

}  // namespace blit

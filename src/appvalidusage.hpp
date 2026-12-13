#pragma once
// "Show the Vulkan spec's statement of the picked problem's VUID"
// (appvalidusage.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class ValidUsageFeature {
public:
    explicit ValidUsageFeature(AppCore& core) : core_(core) {}
    bool row(size_t i);  // Enter on the build's problem i: its statement, if a VUID names it and it has no place (else false)
    void picked();       // the statement of the problem the Problems tab picked
    void sync();         // what the thread read, shown
    void wait();         // (tests) the thread done, and that

private:
    struct ValidUsage;
    void show(const std::string& vuid);
    AppCore& core_;
    std::shared_ptr<ValidUsage> validusage_;  // (made the first time a statement is asked for)
};

}  // namespace blit

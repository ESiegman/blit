#pragma once
// (appblitcrash.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class OwnCrashFeature {
public:
    explicit OwnCrashFeature(AppCore& core) : core_(core) {}
    void start();
    void offer();

private:
    void open(const std::string& path);
    AppCore& core_;
};

}  // namespace blit

#pragma once
// "Compare two arrays…" (apparraycmp.cpp): a feature of its own, through
// AppCore.
#include "appcore.hpp"

namespace blit {

class ArrayCmpFeature {
public:
    explicit ArrayCmpFeature(AppCore& core) : core_(core) {}
    void compare_ask();

private:
    void compare_run(const std::string& a, const std::string& b, const std::string& tol);
    AppCore& core_;
    std::string tol_;  // (the last tolerance typed)
};

}  // namespace blit

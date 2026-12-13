#pragma once
// Numbers: a literal's value in every base, its base cycled, and the
// calculator (appnumber.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class NumberFeature {
public:
    explicit NumberFeature(AppCore& core) : core_(core) {}
    std::vector<std::string> hover(u64 off) const;  // (a literal there: its value each way, for the hover)
    void cycle();
    void calc_open(const std::string& expr);

private:
    AppCore& core_;
};

}  // namespace blit

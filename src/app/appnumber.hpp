#pragma once
// Numbers: a literal's value in every base, and its base cycled
// (appnumber.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "bufferaccess.hpp"
#include "status.hpp"

namespace blit {

class NumberFeature {
public:
    NumberFeature(BufferAccess& docs, Status& status) : docs_(docs), status_(status) {}
    std::vector<std::string> hover(u64 off) const;  // (a literal there: its value each way, for the hover)
    void cycle();

private:
    BufferAccess& docs_;
    Status& status_;
};

}  // namespace blit

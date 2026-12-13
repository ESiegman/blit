#pragma once
// "Show the bit fields of the number at the cursor" (appbitfields.cpp): a
// feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class BitFieldsFeature {
public:
    explicit BitFieldsFeature(AppCore& core) : core_(core) {}
    void show();  // the number at the cursor split into the fields of what it is written to

private:
    AppCore& core_;
};

}  // namespace blit

#pragma once
// Scratch buffers kept between sessions (appscratch.cpp): a feature of its
// own, through AppCore.
#include "appcore.hpp"

namespace blit {

class ScratchFeature {
public:
    explicit ScratchFeature(AppCore& core) : core_(core) {}
    std::string folder() const;  // where they are kept ("": they are not)
    bool kept(const Doc& d) const;  // (an untitled tab with text: kept at quit, not asked about)
    void keep();
    void restore();

private:
    AppCore& core_;
};

}  // namespace blit

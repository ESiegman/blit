#pragma once
// "Document the function (Doxygen, docstring or help block)"
// (appdoccomment.cpp): a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include "appcore.hpp"

namespace blit {

class DocCommentFeature {
public:
    explicit DocCommentFeature(AppCore& core) : core_(core) {}
    bool key(const SDL_KeyboardEvent& k);  // Enter after /**, """ or %: a documentation comment from the function's signature
    void insert();

private:
    AppCore& core_;
};

}  // namespace blit

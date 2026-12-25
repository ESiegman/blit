#pragma once
// "Document the function (Doxygen, docstring or help block)"
// (appdoccomment.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include <string>

#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class DocCommentFeature {
public:
    DocCommentFeature(BufferAccess& docs, Status& status, Workspace& workspace) : docs_(docs), status_(status), workspace_(workspace) {}
    bool key(const SDL_KeyboardEvent& k);  // Enter after /**, """ or %: a documentation comment from the function's signature
    void insert();

private:
    std::string language_here();  // the code's at the cursor
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

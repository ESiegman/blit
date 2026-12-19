#pragma once
// Scratch buffers kept between sessions (appscratch.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class ScratchFeature {
public:
    ScratchFeature(BufferAccess& docs, Status& status, Workspace& workspace) : docs_(docs), status_(status), workspace_(workspace) {}
    std::string folder() const;  // where they are kept ("": they are not)
    bool kept(const Doc& d) const;  // (an untitled tab with text: kept at quit, not asked about)
    void keep();
    void restore();

private:
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

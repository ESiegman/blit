#pragma once
// Scratch buffers kept between sessions (appscratch.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class ScratchFeature {
public:
    ScratchFeature(BufferAccess& docs, Status& status, Workspace& workspace) : docs_(docs), status_(status), workspace_(workspace) {}
    std::string folder() const;  // where they are kept ("": they are not)
    bool kept(const Doc& d) const;  // (an untitled tab with text: kept at quit, not asked about)
    bool keep();  // (at quit) false: not all could be, or they are not kept
    void restore();
    // The files restore() took the tabs from, handed over: whoever has them
    // deletes them once the tabs are kept elsewhere (App::snap_save), or
    // gives them back.
    std::vector<std::string> taken_files() { return std::exchange(taken_, {}); }
    void take_back(const std::vector<std::string>& files) { taken_.insert(taken_.end(), files.begin(), files.end()); }

private:
    std::vector<std::string> taken_;
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit

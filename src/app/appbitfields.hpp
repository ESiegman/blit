#pragma once
// "Show the bit fields of the number at the cursor" (appbitfields.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class BitFieldsFeature {
public:
    BitFieldsFeature(BufferAccess& docs, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug)
        : docs_(docs), status_(status), workspace_(workspace), build_(build), debug_(debug) {}
    void show();  // the number at the cursor split into the fields of what it is written to

private:
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
};

}  // namespace blit

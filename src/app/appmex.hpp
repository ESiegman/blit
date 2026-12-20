#pragma once
// "Debug the MEX file in MATLAB" (appmex.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "matlabaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class MexFeature {
public:
    MexFeature(BufferAccess& docs, Status& status, Workspace& workspace, DebugAccess& debug, MatlabAccess& matlab, SessionAccess& session)
        : docs_(docs), status_(status), workspace_(workspace), debug_(debug), matlab_(matlab), session_(session) {}
    void debug();  // "Debug the MEX file in MATLAB"

private:
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
    MatlabAccess& matlab_;
    SessionAccess& session_;
};

}  // namespace blit

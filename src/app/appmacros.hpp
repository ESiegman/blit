#pragma once
// Vim's macros edited as text (appmacros.cpp): a feature of its own, through
// the parts of AppCore it takes.
#include <string>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class MacrosFeature {
public:
    MacrosFeature(BufferAccess& docs, Status& status, InputAccess& input, Workspace& workspace) : docs_(docs), status_(status), input_(input), workspace_(workspace) {}
    void pick();          // "Edit a macro…"
    bool apply(Doc& d);   // a macro's tab saved: its text is the macro (false: it is not all keys, and why was said)

private:
    void open(char name, const std::string& keys);

    BufferAccess& docs_;
    Status& status_;
    InputAccess& input_;
    Workspace& workspace_;
};

}  // namespace blit

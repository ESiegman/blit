#pragma once
// What .editorconfig files say of a file, read and kept to as it is saved
// (appeditorconfig.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include "bufferaccess.hpp"
#include "workspace.hpp"

namespace blit {

class EditorConfigFeature {
public:
    EditorConfigFeature(BufferAccess& docs, Workspace& workspace) : docs_(docs), workspace_(workspace) {}
    void load(Doc& d);       // its .editorconfig's properties taken
    u32 ruler(Doc& d);       // the column a line is drawn down its text after: its max_line_length, else editor.ruler (0: none)
    void renamed(Doc& d);    // it has a name, or another: they are read again for that one
    void on_save(Doc& d);    // trim_trailing_whitespace and insert_final_newline, before it is written
    std::string dump();      // (the tests: the file in front's properties and where each came from)

private:
    BufferAccess& docs_;
    Workspace& workspace_;
};

}  // namespace blit

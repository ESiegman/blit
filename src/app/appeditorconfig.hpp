#pragma once
// What .editorconfig files say of a file, read and kept to as it is saved
// (appeditorconfig.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class EditorConfigFeature {
public:
    explicit EditorConfigFeature(AppCore& core) : core_(core) {}
    void load(Doc& d);       // its .editorconfig's properties taken
    void on_save(Doc& d);    // trim_trailing_whitespace and insert_final_newline, before it is written
    std::string dump();      // (the tests: the file in front's properties and where each came from)

private:
    AppCore& core_;
};

}  // namespace blit

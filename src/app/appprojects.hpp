#pragma once
// "Add a folder beside the project…", "Remove a folder added beside the
// project…" and "Open a folder in a new window…" (appprojects.cpp): a
// feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class FoldersFeature {
public:
    explicit FoldersFeature(AppCore& core) : core_(core) {}
    void add();     // "Add a folder beside the project…"
    void remove();  // "Remove a folder added beside the project…"
    void window();  // "Open a folder in a new window…"

private:
    AppCore& core_;
};

}  // namespace blit

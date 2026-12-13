#pragma once
// "Compare two folders…" and git difftool -d's two folders: diff -rq over
// them in a tab (appcompare.cpp): a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

struct FolderCompare;  // a folder compare's tab

class FolderCompareFeature {
public:
    explicit FolderCompareFeature(AppCore& core) : core_(core) {}
    void ask();  // "Compare two folders…": the first folder, then the second
    u64 compare(const std::string& a, const std::string& b);  // (its tab's number)
    bool key(const SDL_KeyboardEvent& k);  // Enter: the files compared, or the one opened; r: run again
    std::string dump();

private:
    void fill(Doc& d);
    AppCore& core_;
    std::map<u64, std::shared_ptr<FolderCompare>> cmps_;
};

}  // namespace blit

#pragma once
// "Fetch the Git LFS file", "Fetch the Git LFS files" and "Lock the file
// (Git LFS)" (applfs.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class LfsFeature {
public:
    explicit LfsFeature(AppCore& core) : core_(core) {}
    void fetch(bool all);
    void lock(bool lock);
    void show();

private:
    bool where(std::string* root, std::string* rel);
    AppCore& core_;
};

}  // namespace blit

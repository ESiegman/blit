#pragma once
// "Git: Compare the file by its syntax with a commit…" (appsyntaxdiff.cpp):
// a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class SyntaxDiffFeature {
public:
    explicit SyntaxDiffFeature(AppCore& core) : core_(core) {}
    void pick();  // the file in front against a commit's version, by its syntax

private:
    void show(const std::string& full, const std::string& rev);
    AppCore& core_;
};

}  // namespace blit

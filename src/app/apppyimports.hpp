#pragma once
// "Show the Python import graph" and "Try a regular expression (Python's
// re)…" (apppyimports.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class PyImportsFeature {
public:
    explicit PyImportsFeature(AppCore& core) : core_(core) {}
    void show();  // the project's Python import graph, cycles and import-linter contracts
    void regex_test();  // a regular expression tried with Python's re on the selection or the file

private:
    AppCore& core_;
    u64 problems_ = 0;
    std::string regex_last_;
};

}  // namespace blit

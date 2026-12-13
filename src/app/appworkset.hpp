#pragma once
// A working set per branch (workset.hpp): the files visited on each branch,
// kept, and brought back when the branch is checked out again; the tree and
// Go to file narrowed to them: a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class WorksetFeature {
public:
    explicit WorksetFeature(AppCore& core) : core_(core) {}
    void note();                     // (each frame) the file and place in front, a visit
    void status();                   // (git's status read) another branch: its set brought back (offered, when the switch was not blit's)
    void go();                     // Go to a file of the branch's working set…
    void narrow();                   // the tree narrowed to it, or not
    void forget();                   // this branch's set forgotten
    std::vector<std::string> files();  // (Go to file) this branch's files, full paths, the latest first
    std::string dump();              // (tests) the branch and its files and places

private:
    struct WorkSetUi;
    void bring(const std::string& was);  // its files opened, the latest in front at its place
    AppCore& core_;
    std::shared_ptr<WorkSetUi> workset_;
};

}  // namespace blit

#pragma once
// More of git: the reflog, undoing the last thing git did, fixup commits
// and autosquash, patches out and in, a branch deleted, stashes, a rebase
// onto another branch, and the branch's CI on the status bar: a feature of
// its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class GitMoreFeature {
public:
    explicit GitMoreFeature(AppCore& core) : core_(core) {}
    void reflog();
    void undo();
    void fixup_pick();
    void autosquash();
    void patches_out();
    void patches_in();
    void abort();
    void branch_delete_pick();
    void discard_front();
    void stash_pick(const std::string& verb);
    void rebase_onto_pick();
    void ci_failed_logs();
    std::string ci_status_text();  // the branch's pull request's checks, as the Git tab has them ("" none)

private:
    void reflog_entry(const std::string& full, const std::string& said);
    void reset_to(const std::string& target, const std::string& mode, const std::string& what, const std::string& label);
    void fixup(const std::string& commit, bool squash);
    AppCore& core_;
};

}  // namespace blit

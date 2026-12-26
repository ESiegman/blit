#pragma once
// More of git: the reflog, undoing the last thing git did, fixup commits and
// autosquash, patches out and in, a branch deleted, stashes, a rebase onto
// another branch, and the branch's CI on the status bar: a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "forgeaccess.hpp"
#include "gitaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"

namespace blit {

class GitMoreFeature {
public:
    GitMoreFeature(BufferAccess& docs, Status& status, GitAccess& repo, ForgeAccess& forge, SessionAccess& session)
        : docs_(docs), status_(status), repo_(repo), forge_(forge), session_(session) {}
    void reflog();
    void undo();
    void fixup_pick();
    void autosquash();
    // (mail: the message that says they are saved offers to send them, given
    // the repository, the folder and the files)
    using MailPatches = std::function<void(const std::string& root, const std::string& dir, std::vector<std::string> files)>;
    void patches_out(MailPatches mail);
    void patches_in();
    void abort();
    void branch_delete_pick();
    void revert_pick();
    void discard_front();
    void stash_pick(const std::string& verb);
    void rebase_onto_pick();
    void ci_failed_logs();
    std::string ci_status_text();  // the branch's pull request's checks, as the Git tab has them ("" none)

private:
    void reflog_entry(const std::string& full, const std::string& said);
    void reset_to(const std::string& target, const std::string& mode, const std::string& what, const std::string& label);
    void fixup(const std::string& commit, bool squash);
    BufferAccess& docs_;
    Status& status_;
    GitAccess& repo_;
    ForgeAccess& forge_;
    SessionAccess& session_;
};

}  // namespace blit

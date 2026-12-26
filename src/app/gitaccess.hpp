#pragma once
// GitAccess: git as a feature sees it: what git last said of the repository
// (its summary, status, log, branches and stashes as last read), git run for
// a feature (a command, its text, an act on the repository), git's engine
// and the tabs it fills (show, a file's text at a version, a rebase, a
// binary file's hex diff), a worktree opened, the Git tab shown, the work
// sets' status.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "gitrun.hpp"

namespace blit {

struct GitStatus;       // (git.hpp)
struct GitCommit;
struct GitBranch;
struct GitStash;
class Git;       // (git.hpp)
class Vcs;       // (vcs.hpp)

// What the status bar says of the repository (appgit.cpp).
struct GitSummary {
    bool repo = false, merging = false;
    std::string root, branch, head;
    std::string missing;  // (no repository, as git is not installed where the folder is: said)
    int ahead = 0, behind = 0;
    size_t changed = 0;    // files that differ from the last commit, or are new
    size_t untracked = 0;  // (of them, git's untracked: new)
};

class GitAccess {
public:
    virtual ~GitAccess() = default;

    // What git last said of the repository worked in; a git command's
    // output (`label`: what the user is told it is doing), for code.
    virtual GitSummary git_summary() = 0;
    virtual const Vcs& git_vcs() = 0;  // the words it is asked in, Git's or Jujutsu's (vcs.hpp)
    virtual void git_ask(std::vector<std::string> args, const std::string& label, std::function<void(bool ok, std::string text)> then) = 0;

    // Several git commands one after another for a feature (`steps`, on git's
    // thread: it touches nothing of the window's), then what it said;
    // `changes`: they change the repository, whose status is read again.
    virtual void git_steps(GitSteps steps, const std::string& label, bool changes, std::function<void(bool ok, std::string text)> then) = 0;

    // The URL of the repository's origin ("": none); the Git tab's state
    // read again (where git is on).
    virtual std::string git_origin() = 0;
    virtual void git_refresh() = 0;

    // A git command's text for a tab (`doc`), as the Git tab asks for one: its
    // answer given to that tab's feature (git show's, for a hex diff).
    virtual void git_show(u64 doc, std::vector<std::string> args) = 0;

    // A commit made as the Git tab makes one (its message asked for); git's
    // work under way counted up or down (more: one more), for whether git is
    // busy.
    virtual void git_commit() = 0;

    // Another way to commit (a fixup, what is staged absorbed): `go` once what
    // it takes (`staged`: what is staged, else every change) has been looked at
    // for secrets, as the Git tab's own commits are, and none was found or the
    // user says to go on; `not_done`: what is said when not ("Not absorbed").
    virtual void git_checked(bool staged, const std::string& not_done, std::function<void()> go) = 0;

    virtual void git_busy(bool more) = 0;

    // A count git's state is at (counts up whenever the repository changes:
    // what was read of it is stale).
    virtual u64 git_gen() = 0;

    // What git last said of the repository worked in (null: none, or git is
    // off), the commits the Git tab lists, its branches and its stashes.
    virtual const GitStatus* git_status_known() = 0;

    virtual const std::vector<GitCommit>* git_log_known() = 0;

    virtual const std::vector<GitBranch>* git_branches_known() = 0;

    virtual const std::vector<GitStash>* git_stashes_known() = 0;

    // A git command that changes the repository, as the Git tab runs one (input:
    // what it reads); one run so (git's own run, for the Git tab's status); its
    // output in a tab (doc: that one, 0 a new one).
    virtual void git_act(std::vector<std::string> args, const std::string& label, std::string input) = 0;

    virtual void git_run(std::vector<std::string> args, std::string label) = 0;

    virtual void git_text(u64 doc, std::vector<std::string> args, std::string label) = 0;

    // One of the Git tab's actions by its name ("stage", "push", "delete"...);
    // the Git tab shown.
    virtual void git_command(std::string_view name, const std::string& arg) = 0;

    // A new remote's name and address asked for, then the Git tab's action of
    // that name ("push") done to it (appgitremotes.hpp).
    virtual void git_remote_add(const std::string& then) = 0;

    virtual void panel_show_git() = 0;

    // The branch about to be checked out was changed to from blit: its working
    // set comes back without asking.
    virtual void git_switch_mark() = 0;

    // A git command's output in a tab of its own (git show, a diff: as the Git
    // tab's views, of kind and path, gitui.hpp); a rebase's todo list onto a base.
    virtual void git_open_text(std::vector<std::string> args, const std::string& title) = 0;

    virtual void git_open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path) = 0;

    virtual void git_rebase_open(const std::string& base) = 0;

    // The side panel's tree narrowed to these files (off: all again); whether it
    // is.
    virtual void panel_narrow(const std::vector<std::string>& files, bool on) = 0;

    virtual bool panel_narrowed() = 0;

    // Whether the branch now checked out was changed to from blit (taken: asked
    // once).
    virtual bool git_switched_here() = 0;

    // Git in the editor (appgit.hpp): git itself (git.hpp), run on its own
    // thread, which the tabs' changed lines, blame and diffs are asked of.
    virtual Git& git_engine() = 0;

    // A worktree opened as the folder worked in (`from`: the one it was made
    // from, whose tabs it takes); what git said of the repository read again
    // (the working set of a branch checked out brought back; the scripts'
    // GitStatus handlers told); a commit its pre-commit hook stopped (what it
    // said, the files it was of, to stage its fixes again).
    virtual void worktree_open(const std::string& tree, const std::string& from) = 0;
    virtual void workset_status() = 0;
    virtual void script_git_status(const std::string& root, const std::string& branch) = 0;
    virtual void hook_failed(const std::string& said, const std::vector<std::string>& files, const std::string& root) = 0;

    // A binary file's version come from git show, for the hex diff that waits
    // for it (false: none waits for this tab); a diff of a binary file opened
    // as a hex diff (false: not one).
    virtual bool hexdiff_git_text(u64 doc, bool ok, std::string* text) = 0;
    virtual bool hexdiff_git_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& path, const std::string& root) = 0;
};

}  // namespace blit

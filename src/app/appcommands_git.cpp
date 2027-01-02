// Git's commands, and its forges' (pull requests, issues, CI); the side
// panel's Git tab.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "apppanel.hpp"
#include "git.hpp"
#include "appcallorder.hpp"
#include "appci.hpp"
#include "appghactions.hpp"
#include "appgit.hpp"
#include "appgitlab.hpp"
#include "appgitabsorb.hpp"
#include "appgitmore.hpp"
#include "appissues.hpp"
#include "applfs.hpp"
#include "apppr.hpp"
#include "apppytools.hpp"
#include "appdocs.hpp"
#include "appgitclone.hpp"
#include "appgitmail.hpp"
#include "appgitremotes.hpp"
#include "appcomparerun.hpp"
#include "apprangediff.hpp"
#include "appsecrets.hpp"
#include "appconfigsync.hpp"
#include "appsyntaxdiff.hpp"
#include "appvulns.hpp"
#include "appworkset.hpp"
#include "builds.hpp"

namespace blit {

BLIT_COMMANDS(Git, 3000) {
    cmds.sent("Show or hide who changed each line (git blame)", {key(SDLK_B, kP | kA)}).state = [this] { return pane_->doc->blame_on ? 1 : 0; };
    cmds.own("Git: Re-stage the hook's fixes and commit again", {}, [this] { py_tools().git_hook_again(); });
    cmds.own("Git: Issues\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) issues().list();
    });
    cmds.own("Git: Closed issues\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) issues().list(true);
    });
    cmds.own("Git: Open an issue by number\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) issues().open_number();
    });
    cmds.own("Git: Open the issue in the browser", {}, [this] { issues().tell("browse"); });
    cmds.own("Git: Comment on the issue\xE2\x80\xA6", {}, [this] { issues().tell("comment"); });
    cmds.own("Git: Close the issue\xE2\x80\xA6", {}, [this] { issues().tell("close"); });
    cmds.own("Git: Open the issue again", {}, [this] { issues().tell("reopen"); });
    cmds.own("Git: New issue\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) issues().create();
    });
    cmds.own("Git: Make a pull request of this branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) prs().create();
    });
    cmds.own("Git: Comment on the pull request\xE2\x80\xA6", {}, [this] { prs().tell("comment"); });
    cmds.own("Git: Open the pull request in the browser", {}, [this] { prs().tell("browse"); });
    cmds.own("Git: Approve the pull request", {}, [this] { prs().tell("approve"); });
    cmds.own("Git: Ask for changes to the pull request\xE2\x80\xA6", {}, [this] { prs().tell("request-changes"); });
    cmds.own("Git: Merge the pull request\xE2\x80\xA6", {}, [this] { prs().tell("merge"); });
    cmds.own("Git: Add a line comment to the pending review\xE2\x80\xA6", {}, [this] { prs().pending_add(); });
    cmds.own("Git: Send the pending review\xE2\x80\xA6", {}, [this] { prs().pending_submit(); });
    cmds.own("Git: Compare the file by its syntax with a commit\xE2\x80\xA6", {}, [this] { syntax_diff().pick(); });
    cmds.own("Git: Go to a place in this branch's working set\xE2\x80\xA6", {}, [this] { workset().go(); });
    cmds.own("Git: Narrow the tree to this branch's working set (on or off)", {}, [this] { workset().narrow(); });
    cmds.renamed("Git: Narrow the tree to this branch's working set (or not)", "Git: Narrow the tree to this branch's working set (on or off)");
    cmds.own("Git: Forget this branch's working set", {}, [this] { workset().forget(); });
    cmds.own("Git: Review the changes in call order\xE2\x80\xA6", {}, [this] { call_order().pick(); });
    cmds.own("Git: Mark a function of the review as reviewed (on or off)\xE2\x80\xA6", {}, [this] { call_order().mark(); });
    cmds.renamed("Git: Mark a function of the review as reviewed (or not)\xE2\x80\xA6", "Git: Mark a function of the review as reviewed (on or off)\xE2\x80\xA6");
    cmds.own("Git: Is blit's configuration committed and pushed?", {}, [this] { config_sync().say(); });
    cmds.own("Git: Scan the changes for secrets", {}, [this] { secrets().scan(); });
    cmds.own("Fetch the Git LFS file", {}, [this] { lfs().fetch(false); });
    cmds.own("Fetch the Git LFS files", {}, [this] { lfs().fetch(true); });
    cmds.own("Lock the file (Git LFS)", {}, [this] { lfs().lock(true); });
    cmds.own("Unlock the file (Git LFS)", {}, [this] { lfs().lock(false); });
    cmds.own("Show the Git LFS files and locks", {}, [this] { lfs().show(); });
    cmds.git_action("Git: Commit", "commit");
    cmds.git_action("Git: Amend the last commit", "amend");
    cmds.git_action("Git: Pull", "pull");
    cmds.git_action("Git: Push", "push");
    cmds.git_action("Git: Fetch", "fetch");
    cmds.git_action("Git: Stage all", "stageall");
    cmds.git_named("Git: New branch\xE2\x80\xA6", "New branch", "branch");
    cmds.own("Git: Switch branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().branch_pick("Switch to branch", "switch");
    });
    cmds.git_action("Git: Stash", "stash");
    cmds.git_action("Git: Pop the latest stash", "pop");
    cmds.own("Git: Rebase onto branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().branch_pick("Rebase onto branch", "rebase");
    });
    cmds.own("Git: Merge another branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().branch_pick("Merge branch", "merge");
    });
    cmds.own("Git: Cherry-pick a commit\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().cherry_pick_pick();
    });
    cmds.git_action("Git: Continue the rebase or cherry-pick", "continue");
    cmds.own("Git: Revert a commit\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().revert_pick();
    });
    cmds.git_action("Git: Skip the commit the rebase stopped at", "skipcommit");
    cmds.own("Git: Clone a repository\xE2\x80\xA6", {}, [this] { git_clone().ask(); });
    cmds.own("Git: Remotes\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_remotes().list();
    });
    cmds.own("Git: Add a remote\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_remotes().add();
    });
    cmds.git_named("Git: New tag\xE2\x80\xA6", "New tag", "tag");
    cmds.git_named("Git: New worktree\xE2\x80\xA6", "New worktree for branch", "worktree");
    cmds.own("Git: Pull requests\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) prs().list();
    });
    cmds.own("Git: Open a pull request by number\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) prs().open_number();
    });
    cmds.git_action("Git: Update the submodules", "submodules");
    // (A bisect: started, the commit checked out marked, run by a command
    // or a task, ended; in History, g, b and s mark the commit picked.)
    cmds.own("Git: Bisect: start", {}, [this] {
        if (Commands::git_ready(*this)) git().bisect_start_pick();
    });
    // (Of the commit checked out, as they say: not of the one picked in
    // History, which g, b and s there are for.)
    for (const auto& [title, verb] : {std::pair{"Git: Bisect: the commit checked out is good", "good"}, std::pair{"Git: Bisect: the commit checked out is bad", "bad"},
                                      std::pair{"Git: Bisect: skip the commit checked out", "skip"}})
        cmds.own(title, {}, [this, v = std::string(verb)] {
            if (!Commands::git_ready(*this)) return;
            Commands::show_tab(*this, Commands::kGit, false);
            git().command(v, "HEAD");
        });
    cmds.git_action("Git: Bisect: run a task or a command\xE2\x80\xA6", "bisectrun");
    cmds.git_action("Git: Bisect: end", "bisectreset");
    // (In a diff tab, Enter stages the hunk or the lines chosen, or
    // unstages them; in a file, these take the change the cursor is on.)
    cmds.own("Git: Stage the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().stage_here(true);
    });
    cmds.own("Git: Unstage the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().stage_here(false);
    });
    // (A file's changes since the last commit: gone through, each's old text shown, put back.)
    cmds.own("Git: Go to the next change", {key(SDLK_F5, kA)}, [this] { git().change_go(1); });
    cmds.own("Git: Go to the change before", {key(SDLK_F5, kA | kS)}, [this] { git().change_go(-1); });
    cmds.own("Git: Show the old text of the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().before_show();
    });
    cmds.own("Git: Revert the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().revert_here();
    });
    cmds.own("Git: Show all the changes", {}, [this] {
        if (Commands::git_ready(*this)) git().project_diff("HEAD", false);
    });
    cmds.own("Git: Compare the project with\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().project_pick(false);
    });
    cmds.own("Git: Compare the branch with\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().project_pick(true);
    });
    cmds.own("Git: Show the commit of the line", {}, [this] {
        if (Commands::git_ready(*this)) git().blame_commit();
    });
    cmds.own("Git: Blame the line's commit's parent", {}, [this] {
        if (Commands::git_ready(*this)) git().blame_back();
    });
    cmds.own("Git: Diffs in two columns or one", {}, [this] { git().view_toggle(); });
    cmds.own("Git: Search the history\xE2\x80\xA6", {}, [this] {
        if (!Commands::git_ready(*this)) return;
        find_choose(kFindInput, "Search the history", git().searched(), [this](const std::string& text) {
            Commands::show_tab(*this, Commands::kGit, false);
            git().command("find", text);
        });
    });
    cmds.own("Git: Compare the file with\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().compare_pick();
    });
    cmds.own("Git: Browse the files of a commit\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().browse_pick();
    });
    cmds.own("Git: History of all branches", {}, [this] {
        if (!Commands::git_ready(*this)) return;
        Commands::show_tab(*this, Commands::kGit, false);
        git().command("allbranches", {});
    });
    cmds.own("Git: Rebase interactively onto\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().rebase_onto_pick();
    });
    cmds.own("Git: Merge the file's conflicts", {}, [this] {
        if (pane_->doc->ed.path.empty()) return notify("Not a file in the repository");
        git().merge_open(full_path(pane_->doc->ed.path));  // (out of a repository: by the file's own markers)
    });
    cmds.own("Git: Show or hide the merge's common ancestor", {}, [this] { git().merge_base_toggle(); });
    cmds.own("Git: Edit the hunk, then stage it", {}, [this] {
        if (Commands::git_ready(*this)) git().hunk_edit();
    });
    cmds.own("Git: Resolve the simple conflicts", {}, [this] {
        if (Commands::git_ready(*this)) git().merge_take(0, true);
    });
    cmds.own("Git: Take all theirs in the merge", {}, [this] { git().merge_take_all(GitMerge::Chunk::kTakeTheirs); });
    cmds.own("Git: Take all yours in the merge", {}, [this] { git().merge_take_all(GitMerge::Chunk::kTakeYours); });
    cmds.own("Git: The file's history", {}, [this] {
        if (Commands::git_ready(*this)) git().history(false);
    });
    cmds.own("Git: The history of the lines chosen", {}, [this] {
        if (Commands::git_ready(*this)) git().history(true);
    });
    cmds.own("Git: Copy a link to the lines on the server", {}, [this] {
        if (Commands::git_ready(*this)) git().permalink();
    });
    cmds.own("Git: Where HEAD has been (reflog)\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().reflog();
    });
    cmds.own("Git: Undo the last git action", {}, [this] {
        if (Commands::git_ready(*this)) git_more().undo();
    });
    cmds.own("Git: Fix up a commit with what is staged\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().fixup_pick();
    });
    cmds.own("Git: Squash the fixups into their commits (autosquash)", {}, [this] {
        if (Commands::git_ready(*this)) git_more().autosquash();
    });
    cmds.own("Git: Absorb staged fixes into their commits\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_absorb().show();
    });
    cmds.own("Git: Compare two versions of the branch, commit by commit\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) range_diff().pick();
    });
    cmds.own("Git: Build and test two versions in copies\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) comparison().pick();
    });
    cmds.own("Git: Show the versions built in copies\xE2\x80\xA6", {}, [this] { comparison().kept(); });
    cmds.own("Git: Save commits as patches\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().patches_out([this](const std::string& root, const std::string& dir, std::vector<std::string> files) { git_mail().send(root, dir, std::move(files)); });
    });
    cmds.own("Git: Send patches by mail\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_mail().pick();
    });
    cmds.own("Git: Apply a patch or a mailbox\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().patches_in();
    });
    cmds.own("Git: Stop applying the mailbox (am --abort)", {}, [this] {
        if (Commands::git_ready(*this)) git().act({"am", "--abort"}, "Abort applying patches");
    });
    cmds.own("Git: Read the failed CI jobs' logs into Problems", {}, [this] {
        if (Commands::git_ready(*this)) git_more().ci_failed_logs();
    });
    // (The Git tab's actions on a row, as commands, to find and to bind:
    // on the file or branch in front, or asked for.)
    cmds.own("Git: Abort the merge, rebase or cherry-pick", {}, [this] {
        if (Commands::git_ready(*this)) git_more().abort();
    });
    cmds.own("Git: Delete a branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().branch_delete_pick();
    });
    cmds.own("Git: Discard the file's changes", {}, [this] {
        if (Commands::git_ready(*this)) git_more().discard_front();
    });
    cmds.git_action("Git: Unstage all", "unstageall");
    cmds.git_action("Git: Stash including new files", "stashall");
    cmds.git_action("Git: Stash, keeping what is staged", "stashkeep");
    cmds.git_action("Git: Force push (with lease)", "forcepush");
    for (const auto& [title, verb] : {std::pair{"Git: Apply a stash\xE2\x80\xA6", "apply"}, std::pair{"Git: Pop a stash\xE2\x80\xA6", "pop"},
                                      std::pair{"Git: Drop a stash\xE2\x80\xA6", "drop"}, std::pair{"Git: Show a stash\xE2\x80\xA6", "showstash"}})
        cmds.own(title, {}, [this, v = std::string(verb)] {
            if (Commands::git_ready(*this)) git_more().stash_pick(v);
        });
    // (A Jujutsu repository's own; the others above do there what jj has
    // for it, or say so.)
    cmds.git_action("Jujutsu: Describe the change", "describe");
    cmds.git_action("Jujutsu: New change", "new");
    cmds.git_action("Jujutsu: Squash the change into its parent", "squash");
    cmds.git_action("Jujutsu: Undo", "undo");
    cmds.git_action("Jujutsu: Redo", "redo");
    cmds.git_action("Jujutsu: Move the bookmark here", "movebookmark");
    cmds.git_action("Jujutsu: Push the change as a new bookmark", "pushchange");
    cmds.git_action("Jujutsu: Push the bookmarks deleted here", "pushdeleted");
    struct ByChange {
        const char *title, *prompt, *action;
        bool rewrites;
    };
    for (const ByChange& c : {ByChange{"Jujutsu: New change on\xE2\x80\xA6", "New change on", "new", false}, ByChange{"Jujutsu: Edit a change\xE2\x80\xA6", "Edit which change", "edit", true},
                              ByChange{"Jujutsu: Rebase the change onto\xE2\x80\xA6", "Rebase the change onto", "rebase", false},
                              ByChange{"Jujutsu: Abandon a change\xE2\x80\xA6", "Abandon which change", "abandon", true}})
        cmds.own(c.title, {}, [this, c] {
            if (Commands::git_ready(*this)) git().change_pick(c.prompt, c.action, c.rewrites);
        });
}

BLIT_COMMANDS(Ci, 3100) {
    cmds.own("CI: Show the runs", {}, [this] { ci().runs(); });
    cmds.renamed("Show the CI runs", "CI: Show the runs");
    cmds.own("Run the CI run's failed jobs again", {}, [this] { ci().rerun(false); });
    cmds.own("CI: Cancel the run", {}, [this] { ci().rerun(true); });
    cmds.renamed("Cancel the CI run", "CI: Cancel the run");
    cmds.own("CI: Open the run in the browser", {}, [this] {
        if (!gitlab().browse()) ci().browse();  // (a GitLab pipeline's tab, or a run's)
    });
    cmds.own("CI: Check the workflows (actionlint)", {}, [this] { gh_actions().check(); });
    cmds.own("CI: Run a workflow's job here (act)\xE2\x80\xA6", {}, [this] { gh_actions().run_job(); });
    cmds.own("Check the packages for known vulnerabilities", {}, [this] { vulns().scan(); });
    cmds.own("Accept the secret or the advisory\xE2\x80\xA6", {}, [this] {
        const i64 i = problem_at_hand();
        const std::vector<BuildProblem>& all = builds().build_problems();
        if (i < 0 || static_cast<size_t>(i) >= all.size() || (!secrets().has(all[static_cast<size_t>(i)]) && !vulns().has(all[static_cast<size_t>(i)])))
            return notify("No possible secret or known vulnerability here: pick one in Problems, or put the cursor on its line", 1);
        const BuildProblem p = all[static_cast<size_t>(i)];
        if (secrets().has(p)) return secrets().accept(p, [this] { reload_changed(); });
        vulns().accept(p, [this] {
            reload_changed();
            docs().replace(VulnsFeature::kPage, vulns().page());
        });
    });
    cmds.own("Show the merge requests (GitLab)", {}, [this] { gitlab().mrs(); });
    cmds.own("Show the pipelines (GitLab)", {}, [this] { gitlab().pipelines(); });
}

// The side panel's Git tab: the repository's changes, branches and history (gitpanel.cpp).
void App::panel_show_git() { panel_show_named("Git"); }

BLIT_PANEL(Git, 300) {
    tab.icon = 0xE725;  // (a branch)
    tab.mark = "G";
    tab.shown = [this] {
        if (cfg_.git) git_->refresh();
    };
    tab.gen = [this] { return std::array<u64, 2>{git().gen(), 0}; };
    tab.key_first = [this](const SDL_KeyboardEvent& k) { return git().panel_key(k); };  // (before the panel's own: Esc may mean "not this message", and letters are the message's)
    tab.text = [this](std::string_view text) { return git().panel_text(text); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        git().panel_click(row, col, b);
        return true;
    };
    tab.wheel = [this](float dy) { git().panel_wheel(dy); };
    tab.draw = [this](PanelDraw& d) { git().panel_draw(d.box, d.focus); };
}

}  // namespace blit

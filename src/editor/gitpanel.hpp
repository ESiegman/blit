#pragma once
// The side panel's Git tab (gitpanel.cpp; git.hpp runs git): what git says
// of the folder worked in (GitModel, which the app's diff, merge and rebase
// tabs read too), the tab's rows (the commit message field, what to do, the
// sections of files, stashes, branches, tags, worktrees, submodules and
// commits), its keys and the mouse, and what each action asks of git. The
// app around it (appgit.cpp) has the diff, merge and rebase tabs, the
// marks in the text, and is the Host: what the tab asks of the rest of blit.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "git.hpp"
#include "look.hpp"

namespace blit {

struct TextBox;
class Vcs;
struct VcsAsk;
struct VcsStep;

namespace gitui {

enum : u32 {
    kActNone,
    kActCommit,
    kActPull,
    kActPush,
    kActFetch,
    kActCancel,
    kActAbortMerge,
    kActStage,
    kActUnstage,
    kActDiscard,
    kActOpenFile,
    kActOpenDiff,
    kActSwitch,
    kActMerge,
    kActDeleteBranch,
    kActNewBranch,
    kActStageAll,
    kActShowCommit,
    kActBlame,
    kActRefresh,
    kActInit,  // git init in the folder, which is not a repository yet
    kActLook,  // the folder looked at afresh for a repository (one may have been made there)
    kActStash,
    kActPop,
    kActApply,
    kActDrop,
    kActShowStash,
    kActRebase,     // the branch checked out, onto the one picked
    kActContinue,   // a rebase, a cherry-pick or a revert that stopped for conflicts, once they are settled
    kActAbortRebase,
    kActPick,       // a commit cherry-picked onto the branch checked out
    kActAbortPick,
    kActRevert,     // a commit's changes taken back by a new commit
    kActAbortRevert,
    kActSkipCommit, // what stopped goes on without the commit it stopped at
    kActCopyName,   // the picked commit's hash, or the branch's name, on the clipboard
    kActNewTag,
    kActShowTag,
    kActPushTag,
    kActDeleteTag,
    kActHistory,    // History shows the picked branch's commits (or, again, the checked out one's)
    kActStageHere,  // the change at the cursor (or the lines chosen), staged; in a diff tab or a file
    kActUnstageHere,
    kActShowHere,   // the diff of the file, at that change
    kActOpenTree,     // a working tree, or a submodule, opened as the folder worked in
    kActNewTree,      // a working tree made for a branch, beside the repository
    kActRemoveTree,   // the picked working tree taken away
    kActSubmodules,   // the submodules checked out at the commits the repository wants
    kActBeforeHere,   // the change at the cursor's old text, in a box under it
    kActRevertHere,   // the change at the cursor put back as the last commit has it
    kActAmend,        // the last commit made again: with what is staged, and the message field's words (or its own)
    kActBisectStart,  // git bisect started (with the commits named: the bad one, then good ones)
    kActBisectGood,   // the commit picked (or checked out) marked good, bad, or skipped
    kActBisectBad,
    kActBisectSkip,
    kActBisectRun,    // git bisect run with a command (none: which is asked, Host::bisect_pick)
    kActBisectReset,  // the bisect ended, back where it started
    kActIgnore,       // a file git does not know (a build's output) added to the repository's .gitignore
    kActMoreHistory,  // History: more of it (a hundred commits more)
    kActForcePush,    // the branch pushed over what the server has (--force-with-lease --force-if-includes), asked first
    kActStashAll,     // a stash of the changes and the files git does not know yet (stash -u)
    kActStashKeep,    // a stash of the changes that leaves what is staged staged (stash --keep-index)
    kActUnstageAll,   // nothing staged any more (the changes kept in the files)
    kActBrowse,       // the files of the picked commit, branch, tag or stash browsed in the Files tab, not checked out
    // Jujutsu's own (vcs.hpp says what each runs).
    kActDescribe,      // the message field's words, the change's description
    kActNewChange,     // a new change, on the picked one or the one being worked on
    kActEdit,          // the picked change worked on again
    kActSquash,        // a change's (or one file's) changes moved into its parent
    kActAbandon,       // the picked change taken out
    kActUndo,          // the last action taken back
    kActRedo,          // and done again
    kActMoveBookmark,  // a bookmark moved to the picked change, or to where the work is
    kActPushChange,    // the change pushed with a new bookmark made for it
    kActPushDeleted,   // the bookmarks deleted here deleted on the server
};

// The remote a branch that follows none is pushed to: remote.pushDefault,
// the only remote, or origin; "" when there are several and none of those
// (which, is asked), or none at all.
std::string push_remote(const GitStatus& st);

// What a diff tab shows: a file's changes not staged yet, what of it is
// staged (both can be staged or unstaged a hunk or a line at a time), or
// something else (a commit, a stash), only to read.
enum : u8 { kViewChanges, kViewStaged, kViewOther };

// The first line of what git said; of a line it wrote over (its progress,
// ended by a carriage return), the last of what it wrote.
inline std::string first_line(const std::string& s) {
    std::string line = s.substr(0, s.find('\n'));
    while (line.ends_with('\r')) line.pop_back();
    const size_t cr = line.rfind('\r');
    return cr == std::string::npos ? line : line.substr(cr + 1);
}

// Why a git command failed: the first line git (or jj) said so on ("fatal:",
// "error:" or "Error:", after what it said it was doing, as worktree add does), else
// the first line.
inline std::string why_failed(const std::string& s) {
    // (A merge, rebase or pick that stopped at conflicts: which files, not
    // git's first line, "Auto-merging x". Its words differ by the kind:
    // "(content): Merge conflict in FILE", "(modify/delete): FILE deleted in
    // A and modified in B. ...", "(rename/delete): FILE renamed to ...";
    // one that names no file so is only counted.)
    std::string conflicts;
    size_t count = 0, named = 0;
    for (size_t at = 0; at < s.size();) {
        const size_t nl = std::min(s.find('\n', at), s.size());
        std::string_view line = std::string_view(s).substr(at, nl - at);
        at = nl + 1;
        if (const size_t over = line.rfind("\rCONFLICT ("); over != std::string_view::npos) line.remove_prefix(over + 1);  // (after a rebase's progress)
        const size_t said = line.find("): ");
        if (!line.starts_with("CONFLICT (") || said == std::string_view::npos) continue;
        ++count;
        constexpr std::string_view kIn = "Merge conflict in ";
        const std::string_view kind = line.substr(10, said - 10), words = line.substr(said + 3);
        std::string_view file;
        if (words.starts_with(kIn)) file = words.substr(kIn.size());
        else if (const size_t end = words.find(kind == "modify/delete" ? " deleted in " : " renamed to "); end != std::string_view::npos && (kind == "modify/delete" || kind.starts_with("rename/"))) file = words.substr(0, end);
        if (!file.empty() && ++named <= 3) conflicts += (conflicts.empty() ? "" : ", ") + std::string(file);
    }
    if (count)
        return std::to_string(count) + (count == 1 ? " conflict" : " conflicts") + (named ? ": " + conflicts : std::string()) + (named > 3 || (named && named < count) ? ", \xE2\x80\xA6" : "") +
               " (Enter on one under Conflicts merges it)";
    for (size_t at = 0; at < s.size();) {
        const size_t nl = s.find('\n', at);
        const std::string line = first_line(s.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        if (line.starts_with("fatal:") || line.starts_with("error:") || line.starts_with("Error:")) return line;
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    return first_line(s);
}

inline std::string_view name_of(std::string_view path) {
    while (path.size() > 1 && path.back() == '/') path.remove_suffix(1);
    const size_t slash = path.find_last_of('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

}  // namespace gitui

// What git has said of the folder worked in, and where it was pointed.
struct GitModel {
    GitStatus status;
    std::vector<GitBranch> branches;
    std::vector<GitCommit> log;
    std::string log_of;  // the branch History shows (empty: the one checked out; "--all": every one)
    std::string log_find;  // what History is searched for (empty: none)
    bool log_more = false;  // History has more commits than it lists (kActMoreHistory)
    std::vector<GitGraphRow> graph;  // History's lanes, a row a commit (none while searched: what is found is not one line of descent)
    std::vector<std::string> tags;
    std::vector<GitStash> stashes;
    std::vector<GitWorktree> worktrees;  // (this one first)
    std::vector<GitSubmodule> submodules;
    // Where git was last pointed: the working directory, or while there
    // is none, the project of this document. `known`: git has answered.
    std::string dir;
    u64 doc = 0;
    bool started = false, rooted = false, known = false;
    std::string busy;   // the command that is running
    std::string note;   // how the last one went
    std::string said;   // all git said when it failed (Enter or a click on the note shows it), when the note is less
    std::string new_tree;  // the working tree New worktree is making (opened once it is made)
    std::string ignoring;  // the file Ignore just added to .gitignore: checked in the next status (still listed: the pattern did not take)
    // A change of branch asked for here (not in a terminal): when it was,
    // so that the working set of the branch comes back without asking
    // (appworkset.cpp). 0: none.
    u64 switching_ns = 0;
    std::string merging;   // the branch the last merge was of (offered again with --autostash when changes were in its way)
    std::string reverted;  // the commit the last revert was of (a merge: offered again with the side to keep)
    std::string rebasing, deleting;  // the same of the last rebase's (what it was onto), and of the last branch deleted (offered again with -D when it was not merged)
    bool note_bad = false;
    bool scanning = false;     // a commit's changes being looked at for secrets (the commit made when they have been)
    bool two_columns = false;  // diff tabs open in two columns (as the last one was turned to)
};

class GitPanel {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual void redraw() = 0;
        virtual bool git_on() = 0;  // (git.enabled)
        virtual int panel_px() = 0;
        virtual u32 guide_inks() = 0;  // (how many colours the theme has for indent lines: History's lanes take them)
        virtual bool mouse_at(int* px, int* py) = 0;  // where the mouse is over the window, in pixels (false: not over it)
        virtual void notify(const std::string& text, int level = 0) = 0;
        virtual bool confirm(const std::string& question, const char* yes) = 0;
        // What a commit would take, looked at for keys and tokens
        // (git.secret_scan), off the main thread: then is called on it
        // with the first found, said ("": none), and why they could not be
        // looked at ("": they were). False: not looked at all (then is not called).
        virtual bool secret_in_commit(const std::string& root, const Vcs& vcs, bool staged, std::function<void(const std::string& secret, const std::string& unread)> then) {
            (void)root, (void)vcs, (void)staged, (void)then;
            return false;
        }
        virtual bool open_path(const std::string& path) = 0;
        virtual void copy(const std::string& text) = 0;  // (to the clipboard)
        // The document in front (its id, and whether it is only to read: a
        // diff tab's, nobody's project), the folder worked in ("": none),
        // the default one.
        virtual u64 front_doc(bool* read_only) = 0;
        virtual std::string folder() = 0;
        virtual std::string default_workdir() = 0;
        // The others an action concerns: git init run in a terminal, the
        // folder worked in changed, the tab shown, a worktree opened, a diff
        // tab or a file's merge opened, the change at the cursor staged.
        virtual void init_repo(const std::string& dir) = 0;
        virtual void set_workdir(const std::string& dir) = 0;
        virtual void show_git() = 0;
        virtual void worktree_open(const std::string& tree, const std::string& root) = 0;
        virtual void open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path, u32 goto_line = 0) = 0;
        virtual void rebase_open(const std::string& base) = 0;
        virtual void browse(const std::string& rev) = 0;  // a revision's files, in the Files tab
        virtual void view_toggle() = 0;  // (the diff tab in front in two columns, or back in one)
        virtual void merge_open(const std::string& full) = 0;
        virtual void stage_here(bool stage) = 0;
        virtual void blame_toggle() = 0;  // (the file in front's blame, shown or not)
        virtual std::string blame_keys() { return "Cmd+Option+B"; }  // (its key as the command has it now, "Cmd+Option+B" written: "" if none)
        virtual void remote_add(const std::string& then) = 0;  // (a remote asked for and added, then the action of that name, "push", done to it)
        virtual void bisect_pick() = 0;   // (what git bisect run runs, asked: a task, its exit status or its benchmark results deciding)
        // A row's right-click menu: what it can do, by name, one chosen (-1: none).
        virtual void choose_item(const std::string& title, std::vector<std::string> items, std::function<void(int)> chose) = 0;
        // The pull request of the branch checked out and its checks, in a few
        // words ("#12 ✓3 ✗1"), as last heard ("": none, or not known yet).
        virtual std::string branch_pr(const std::string& root, const std::string& branch) = 0;
    };

    GitPanel(Host& host, Git& git, u64& gen);
    ~GitPanel();
    GitPanel(const GitPanel&) = delete;
    GitPanel& operator=(const GitPanel&) = delete;

    GitModel& model();
    const GitModel& model() const;
    // What git has finished: a status (whether its HEAD or root moved), an
    // action (a worktree it made, to open: ""); what runs now.
    bool take_status(Git::Result& r);
    std::string take_action(Git::Result& r);
    bool take_busy(const std::string& busy);  // (whether it changed)
    bool scanning() const;                     // (a commit waits for its changes to be looked at for secrets)
    const Vcs& vcs() const;                    // (what the repository is kept with: Git's words, or Jujutsu's)

    void git_follow();
    void git_do(u32 action, const std::string& arg = {});
    void git_command(std::string_view name, const std::string& arg);
    // A commit about to be made (`go`), once what it takes (`staged`: what is
    // staged, else every change) has been looked at for secrets and none was
    // found, or the user says to go on; `not_done` is what is said when it is
    // not ("Not committed"). Every way to commit goes through it.
    void secrets_then(bool staged, const std::string& not_done, std::function<void()> go);
    void git_rows();
    void git_panel_draw(TextBox& box, bool focused);
    bool git_panel_key(const SDL_KeyboardEvent& k);
    bool git_panel_text(std::string_view text);
    void git_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    void git_panel_wheel(float dy);
    void git_message_changed();
    std::string git_graph_dump();
    std::string git_field_dump();
    std::string git_note_dump();

private:
    struct State;
    VcsAsk asked(u32 action, const std::string& arg) const;  // what an action is about: its argument, or the row picked
    bool take_step(u32 action, VcsStep step);                // what it comes to, run or said (false: the tab's own to do)
    void ask_message(const std::string& note);               // the message field, in view, to be typed into
    void set_message(const std::string& text);
    Host& host_;
    Git& git_;
    u64& gen_;
    std::unique_ptr<State> s_;
};

}  // namespace blit

#pragma once
// What the Git tab, its diffs and its actions need of a version control
// program, so that they work on a Git and on a Jujutsu repository alike:
// the words of each question (the diff of a file, a commit shown, a file's
// history), and what each of the tab's actions runs, what it says first,
// and what it is called there. Git's are here and Jujutsu's are, side by
// side (vcs.cpp); the worker that runs them is git.hpp's, their answers
// have one form. Words whose first is "jj" are jj's, the others git's.
#include <string>
#include <string_view>
#include <vector>

#include "git.hpp"

namespace blit {

using VcsWords = std::vector<std::string>;

// What an action is asked of: the row picked in the tab, or a name given.
struct VcsAsk {
    enum Of : u8 { kNothing, kFile, kBranch, kCommit, kStash, kTag, kTree, kModule, kNamed };  // (kNamed: given by name, of no row)
    Of of = kNothing;
    std::string name;                  // the file's path, the branch, the commit
    const GitEntry* entry = nullptr;   // kFile's (or null)
    const GitCommit* commit = nullptr; // kCommit's (or null)
    bool remote_branch = false;        // kBranch: a server's
    std::string message;               // what the message field has
    std::string server;                // the server tags go to
};

// What it comes to: words to run, with a question to ask first; or why it
// is not run. Not `handled`: the tab does it itself (it opens a view, asks
// for a name, looks for secrets first).
struct VcsStep {
    bool handled = false;
    VcsWords args;
    std::string label;      // how the tab says it is running, and how it went ("Push")
    std::string input;      // for its standard input
    std::string ask, yes;   // the question, and the button that says yes
    std::string note;       // said in place of running anything
    bool bad = false;       // (and it is a mistake, not only news)
    bool switches = false;  // another branch comes with its files
    std::string net;        // what goes over the network ("git fetch", for the log of it)
};

// A key of the tab for the row picked, where it is not Git's own.
struct VcsKey {
    char key = 0;           // the letter, '\r' Enter, '\b' Backspace
    const char* what = "";  // what it does, in a word, at the foot
    std::string menu;       // and in the row's right-click menu
    u32 action = 0;         // (gitui's)
};

class Vcs {
public:
    virtual ~Vcs() = default;
    virtual VcsKind kind() const = 0;
    virtual const char* name() const = 0;     // the program, "git"
    virtual bool staging() const = 0;         // changes are staged before they are committed
    virtual const char* base() const = 0;     // the commit the files are compared with, as it is written: "HEAD"
    virtual const char* base_said() const = 0;  // "the last commit"
    virtual const char* branch_said() const = 0;  // what a branch is called: "branch"

    // Words that read. `rev`: a commit, a branch, a tag, or what was typed.
    virtual VcsWords show(const std::string& rev) const = 0;                          // a commit: its message, its files, its diff
    virtual VcsWords brief(const std::string& rev) const = 0;                         // a commit: its message and its files' names, for revision_preview (revisions.hpp)
    virtual VcsWords show_stash(const std::string& stash) const = 0;
    virtual VcsWords file_diff(const std::string& rel, bool staged) const = 0;        // what is changed of a file (or staged)
    virtual VcsWords file_since(const std::string& rev, const std::string& rel) const = 0;  // a file now against a commit's
    virtual VcsWords file_at(const std::string& rev, const std::string& rel) const = 0;     // a file as a commit has it ("": as staged)
    virtual VcsWords project_since(const std::string& rev, bool branch) const = 0;    // every file; `branch`: only since the two went apart
    virtual VcsWords file_history(const std::string& rel) const = 0;                  // the commits that changed it, each with its diff
    // The program and all its words that print the changes a commit would
    // take, for the look for secrets (`dir`: the repository, `root`, as the
    // machine it is on names it). May run git: not on the main thread.
    virtual VcsWords uncommitted(const std::string& root, const std::string& dir, bool staged) const = 0;

    // The tab: the actions that have a row, what a row says ("": the tab's
    // own words), the keys for a kind of row (none: Git's, the tab's own).
    virtual std::vector<u32> rows(const GitStatus& st, bool remote) const = 0;
    virtual std::string label(u32 action, const GitStatus& st, const std::string& message) const = 0;
    virtual bool own_keys() const { return false; }
    virtual std::vector<VcsKey> keys(const VcsAsk& picked, const GitStatus& st) const {
        (void)picked, (void)st;
        return {};
    }
    // What a commit runs, and a push to that remote (`force`: over what the
    // server has).
    virtual VcsStep commit(const std::string& message, const GitStatus& st) const = 0;
    virtual VcsStep push(const std::string& remote, bool force, const GitStatus& st) const = 0;
    // What any other action runs.
    virtual VcsStep step(u32 action, const VcsAsk& ask, const GitStatus& st) const = 0;
};
const Vcs& vcs_of(VcsKind kind);

// What a command's words ask, whichever program's: "diff", "show", "log".
std::string_view vcs_verb(const VcsWords& args);
// Whether they are a diff of the files as they are now (which changes as
// they do), not one between two commits.
bool vcs_of_files(const VcsWords& args);
// The commit whose version of the file is a one-file diff's old side ("":
// the staged one's); false where that is no single commit's. `staged`: the
// diff is of what is staged.
bool vcs_old_side(const VcsWords& args, bool staged, std::string* rev);
// How a revision is shown in a title: a whole hash cut to ten.
std::string vcs_short(const std::string& rev);

}  // namespace blit

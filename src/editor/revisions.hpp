#pragma once
// The list every Git question for a commit, a branch or a tag asks with: its
// rows in their one order (those last used, the branches, the tags, the
// commits), what is typed in it read as a revision, and the preview of a
// revision (its message and its files) from what git or jj printed.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "git.hpp"

namespace blit {

// What there is to choose from: what git or jj last said of the repository.
struct RevisionsKnown {
    const std::vector<GitBranch>* branches = nullptr;
    const std::vector<std::string>* tags = nullptr;
    const std::vector<GitCommit>* log = nullptr;  // (History's, newest first)
    std::string upstream;                         // the branch the one checked out follows
    std::string base, base_said, branch_said;     // (Vcs's: "HEAD", "the last commit", "branch")
    bool jj = false;
};

// What a question takes.
struct RevisionWants {
    bool branches = true, remotes = true, tags = true, commits = true;
    bool current = false;       // the branch checked out too
    bool base = false;          // what the files are compared with, before the commits
    bool follows_first = true;  // the branch the one checked out follows, before the others
    bool changes = false;       // a Jujutsu change by its own id, not its commit's
    bool for_git = false;       // (what is chosen goes to git itself, in a Jujutsu repository too)
    std::function<bool(const GitCommit&)> leave_out;                // commits not to list (asked of each once, newest first)
    std::function<std::string(const GitCommit&, size_t)> said;  // what a commit's row ends with (which of those listed, from 0); none: who and when
};

struct Revision {
    enum Kind : u8 { kBranch, kTag, kCommit };
    std::string rev, row;  // what git is given, what is shown
    Kind kind = kCommit;
};

struct RevisionList {
    std::vector<Revision> rows;
    std::vector<std::string> left;  // branches and tags past the most that are listed: taken when typed whole
};

// A question: what is asked, which revisions answer it, the one it starts on
// ("": the first row), and who hears the answer.
struct RevisionAsk {
    // An answer that is no revision, listed before them: the revision whose
    // message and files are beside it, or else a line about it.
    struct Other {
        std::string row, rev, about;
    };
    std::string prompt;
    RevisionWants wants;
    std::string start;
    bool typed = true;  // what is typed and no row has is an answer too
    bool hash = false;  // the answer is the commit's whole hash, and one there is
    std::string none;   // said when there is nothing to choose ("": the list opens all the same)
    std::string note;   // said under the list, where it has nothing of its own to say there
    std::function<void(const std::string& rev)> chose;
    std::vector<Other> others;
    std::function<void(size_t i)> chose_other;
    // What is typed that is no revision but an answer all the same (a file):
    // what Enter does with it ("": it is none), and it given.
    std::function<std::string(const std::string& typed)> reads;
    std::function<void(const std::string& typed)> chose_typed;
};

constexpr size_t kRevisionsMost = 5000;  // branches listed, and tags
constexpr size_t kRevisionsUsed = 5;     // of those last used, so many go first

// `used`: those chosen before, the last first.
RevisionList revision_rows(const RevisionsKnown& known, const RevisionWants& wants, const std::vector<std::string>& used, size_t most = kRevisionsMost);

// What is typed, without the spaces around it ("": nothing, or `why` it is
// no revision).
std::string revision_read(std::string_view typed, std::string* why);
// Whether what is typed can only be a revision, whatever rows have its
// letters: HEAD~3, main^, HEAD@{1}, @-, a hash or a name that is not listed.
bool revision_whole(std::string_view typed, const RevisionList& list, bool jj);

// What Vcs::brief() printed, as it is shown: the commit and what points at
// it, who and when, its message, its files. Cut to what can be looked at.
// "": it is not that.
std::string revision_preview(std::string_view printed);

}  // namespace blit

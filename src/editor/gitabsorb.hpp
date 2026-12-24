#pragma once
// Staged fixes put into the commits they belong to ("Git: Absorb the staged
// changes into their commits"). Each staged change is followed back through
// the branch's own commits, line by line, to the one commit that wrote the
// lines it changes (or that it was put beside). One whose lines are of
// several commits, or of none of the branch's, is unclear, and stays staged.
//
// The commits are then written again, each with its fixes in it, without
// touching the files or the index: what a commit holds of a file is worked
// out here, git fast-import writes it, and the branch is moved at the very
// end. So there is nothing to conflict, what stays staged is staged as it
// was, and one reset takes it all back.
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "gitrun.hpp"

namespace blit {

// The refs a branch's own commits are told by (`git for-each-ref` with
// kBranchRefsFormat over refs/heads and refs/remotes).
extern const char* const kBranchRefsFormat;
struct BranchRefs {
    std::string current;             // the branch checked out ("": none)
    std::vector<std::string> own;    // its own copies on servers (what it follows, or has its name), whole refs
    std::vector<std::string> trunk;  // the branches it left: each server's default one, and main or master here
    bool remotes = false;            // there are servers' branches at all
};
BranchRefs parse_branch_refs(std::string_view text);
// The words after a revision that leave out the commits which are not the
// branch's own: on any server's branch but its own copies, or on main here.
std::vector<std::string> own_commits_only(const BranchRefs& refs);

// A file a commit (or the index) changed, as git's raw diffs have it.
struct RawChange {
    std::string old_mode, new_mode, old_id, new_id;
    char status = 0;         // A, D, M, T, R, U
    std::string from, path;  // (from: other than path only for a rename)
};
// `git diff-index --raw -z`; and `git diff-tree --stdin --raw -z`, each
// commit's changes by its hash.
std::vector<RawChange> parse_raw_changes(std::string_view z);
std::map<std::string, std::vector<RawChange>> parse_raw_commits(std::string_view z);

// `git cat-file --batch`: each object's contents by its name.
using GitObjects = std::map<std::string, std::shared_ptr<const std::string>, std::less<>>;
GitObjects parse_objects(std::string_view batch);

struct AbsorbCommit {
    std::string full, hash, subject;
    std::string tree, author, encoding, message;  // as the commit has them (author: "Name <email> time zone")
    std::vector<std::string> parents;
    std::vector<RawChange> changes;
    bool pushed = false;  // on the branch's own copy on a server already
};
// A commit object's text, read into it (false: it is not one).
bool parse_commit_object(std::string_view text, AbsorbCommit* out);

struct AbsorbHunk {
    std::string path;                      // from the top of the repository, as it is now
    u32 old_line = 0, new_line = 0;        // from 0, in the last commit's text and in the index's
    std::vector<std::string> gone, added;  // whole lines, each with its end
    std::vector<std::string> before, after;  // a couple of lines around it
    int commit = -1;                       // the one it belongs to (AbsorbPlan::commits); -1: unclear
    std::string why;                       // and why it is
    bool left_out = false;                 // the user leaves it staged
    std::vector<u32> at;                   // where it is in each commit's version from `commit` on (by commit - `commit`)
    bool taken() const { return commit >= 0 && !left_out; }
};

struct AbsorbPlan {
    std::string head, staged;           // HEAD, and what was staged (its raw diff), when it was worked out
    std::string server;                 // the branch's copy on a server, by name, if it has one
    std::vector<AbsorbCommit> commits;  // the branch's own, oldest first
    std::vector<AbsorbHunk> hunks;      // by file, then by line
    GitObjects objects;
    struct Version {
        std::string path, mode, id;  // ("": the commit has no such file)
    };
    std::map<std::string, std::vector<Version>> versions;  // a file's after each commit, by its path now
    size_t taken() const;            // changes that go into a commit
    size_t into() const;             // and how many commits they go into
    bool changes_pushed() const;     // one written again is on the server already
};
// The plan's hunks and versions, worked out from its commits, what is
// staged and the objects both name.
void absorb_plan(AbsorbPlan* plan, const std::vector<RawChange>& staged);

// The plan as a tab shows it: a commit after another (the newest first),
// each with the changes that go into it, then what stays staged and why.
struct AbsorbPage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;  // 1 added, 2 taken away, 3 the accent, 4 quieter
    struct Line {
        int commit = -1, hunk = -1;
    };
    std::vector<Line> lines;
    i64 line_of_hunk(int hunk) const;  // (-1: it is not there)
};
AbsorbPage absorb_page(const AbsorbPlan& plan);

// What git fast-import is given to write the commits again with the changes
// taken in them: from the first that changes on. It prints each new
// commit's hash, in order, and leaves no ref.
std::string absorb_stream(const AbsorbPlan& plan, const std::string& committer);
// The first commit that changes (-1: none).
int absorb_first(const AbsorbPlan& plan);

// Run on git's thread: the plan read from the repository; and carried out
// (what it said), but only if neither the branch nor what is staged has
// changed since (*moved: one has).
bool absorb_read(const GitCaller& git, AbsorbPlan* plan, std::string* why);
bool absorb_apply(const GitCaller& git, const AbsorbPlan& plan, bool* moved, std::string* said);

}  // namespace blit

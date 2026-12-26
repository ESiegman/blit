#pragma once
// Git, by running the `git` program. Everything that waits (a status, a
// fetch from a server, a blame of a long file) happens on a thread of its
// own; the editor queues a request and later picks up a result that is
// already parsed. Nothing here links against a git library, so whatever the
// user's git can do (credential helpers, ssh agents, hooks, their settings)
// works the way it does in their terminal.
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "buffer.hpp"
#include "githunk.hpp"
#include "gitrun.hpp"

namespace blit {

// One changed file. `index` and `work` are git's letters for what is staged
// and what is not: M modified, A added, D deleted, R renamed, C copied, T
// type changed, U unmerged, '.' nothing; an untracked file is '?' in both.
struct GitEntry {
    std::string path;
    std::string from;  // what it was renamed from
    char index = '.', work = '.';
    bool conflict = false;
    bool staged() const { return index != '.' && index != '?' && !conflict; }
    bool unstaged() const { return (work != '.' || index == '?') && !conflict; }
};

// What a repository is kept with. (One with both has Jujutsu's own view:
// what git sees of it there is only a copy jj keeps up to date.)
enum class VcsKind : u8 { kGit, kJj };

struct GitStatus {
    bool repo = false;
    VcsKind kind = VcsKind::kGit;
    std::string notice;    // something to say of how it was read, once ("jj is not installed on this Mac: Git's view of it is shown")
    std::string missing;   // (not one, as git is not installed where it is: said, "git is not installed on this Mac")
    std::string root;      // the top of the working tree
    std::string branch;    // empty when no branch is checked out
    std::string upstream;  // the branch it follows, if any
    std::string head;      // the commit, shortened
    std::string head_full; // and whole
    int ahead = 0, behind = 0;
    bool compared = false; // that branch is known here: ahead and behind are counted
    bool merging = false;  // a merge is under way (it stopped for conflicts)
    bool rebasing = false, picking = false;  // and a rebase, or a cherry-pick
    bool reverting = false;  // and a revert
    bool skips = false;      // what stopped is at a commit it can go on without (a rebase stopped by `edit` or `break` is not)
    bool halfway() const { return merging || rebasing || picking || reverting; }
    std::vector<GitEntry> entries;
    // The message git wrote for the commit a merge, a cherry-pick, a revert or a
    // stopped rebase will make (MERGE_MSG; a rebase's message), its
    // comments left out; and the last commit's whole message.
    std::string merge_msg, head_message;
    std::string origin;  // the URL of the remote called origin ("": none)
    std::vector<std::string> remotes;  // every remote's name
    std::string push_default;          // remote.pushDefault ("": not set)
    // A bisect under way (git bisect): the commits marked bad (the newest
    // one, as git keeps it), good and skipped, by their whole hashes, and
    // how many may still be the first bad one (those of the bad commit's
    // history that no good commit has: 0, not known while either is
    // missing; 1, the bad one is the first, found).
    struct Bisect {
        bool on = false;
        std::string bad;
        std::vector<std::string> good, skip;
        u32 left = 0;
    } bisect;
    // The change being worked on in a Jujutsu repository (jj.hpp): the
    // working tree is always in one, so nothing is staged; `head` above is
    // its parent, `branch` the nearest bookmark.
    struct Change {
        std::string id, commit;            // the change's id, shortened, and the commit it is now, whole
        std::string description;
        std::vector<std::string> parents;  // commits, whole
        bool empty = false, conflict = false, divergent = false, immutable = false;
        bool colocated = false;            // git's own folder is beside jj's: git's words work there too
        bool bookmark_behind = false;      // the nearest bookmark is not at the last change with something in it
        std::string undo, redo;            // what Undo would undo, and Redo do again ("": nothing)
    } change;
    std::vector<std::string> ignored;  // what .gitignore leaves out (a folder with its slash, all of it), from the top; the file tree dims it
};

// Whether that is a commit's (or a file's) whole id, and no more: 40 digits,
// or 64 in a repository of SHA-256 ones (git init --object-format=sha256).
bool is_object_id(std::string_view s);

// The GitHub repository a remote's URL is, as gh's -R takes it ("owner/name";
// "" if it is not GitHub's): https://github.com/o/r(.git),
// git@github.com:o/r(.git), ssh://git@github.com/o/r(.git).
std::string github_repo(std::string_view url);

// The kind of server a remote's URL is on, for the form of its web
// addresses: "github" (also GitHub Enterprise's, and any host not known),
// "gitlab", "bitbucket", "gitea" (Gitea, Forgejo, Codeberg), "sourcehut";
// "" when the URL cannot be read.
std::string forge_of(std::string_view url);
// Whether the URL's host says which kind of server it is (a name with
// github, gitlab, bitbucket, gitea, codeberg or forgejo in it, or
// git.sr.ht), rather than forge_of's taking it for GitHub's.
bool forge_named(std::string_view url);
// The host a remote's URL names (with its port, for http(s)), lower case;
// "" when it cannot be read. (git.forges is by it.)
std::string forge_host(std::string_view url);
// The web address of lines [first, last] (from 1; last <= first: the one
// line) of a file (`rel`, from the top of the repository) as commit `sha`
// has it, on the server a remote's URL names (https, ssh or scp's form):
// GitHub's .../blob/SHA/PATH#L10-L20, GitLab's .../-/blob/SHA/PATH#L10-20,
// Bitbucket's .../src/SHA/PATH#lines-10:20, Gitea's
// .../src/commit/SHA/PATH#L10-L20. `forge` "" takes forge_of(url)'s.
std::string permalink(std::string_view url, std::string_view forge, std::string_view sha, std::string_view rel, u32 first, u32 last);

// What gh said when it failed, for the user: its usual complaints in words
// that say what to do (no GitHub remote, not signed in), else its first
// line after "gh: ". (code < 0: it did not run; err says why.)
std::string gh_failed(int code, const std::string& out, const std::string& err);

// A message as git writes it for an editor, without its comment lines
// ("#" first) and the empty lines at its end.
std::string message_without_comments(std::string_view text);

struct GitBranch {
    std::string name;
    bool current = false, remote = false;
    bool conflict = false;  // (a Jujutsu bookmark moved to two places at once)
};

struct GitCommit {
    std::string hash, author, when, subject;
    std::string full;                  // the whole hash
    std::vector<std::string> parents;  // theirs, whole
    std::string refs;                  // what points at it, as git decorates it ("HEAD -> main, origin/main, tag: v1")
    i64 time = 0;                      // committed, in seconds since 1970
    // Of a Jujutsu change (whose id `hash` is, not its commit's): the one
    // being worked on, one that is not to be rewritten, with nothing in it,
    // with conflicts, or with another commit of the same id.
    enum : u8 { kWorking = 1, kImmutable = 2, kEmpty = 4, kConflict = 8, kDivergent = 16 };
    u8 marks = 0;
};

// History as a graph: for each commit of a log (newest first), the row of
// cells before it that draws the lanes, worked out from the parents (a
// lane for each line of descent shown: a commit on its lane, ● ; lanes
// passing │, a branch that started there joining it ╯ ╰, a merge's other
// parent starting one ╮ ╭ or joining one that is there ┤ ├, ─ and ┼ between).
// Each cell is a character (U' ' for none) and the lane it is of, by which
// it is coloured; at most `most_lanes` are drawn, the rest cut.
struct GitGraphRow {
    std::u32string cells;
    std::vector<u8> lanes;
};
std::vector<GitGraphRow> graph_lanes(std::span<const GitCommit> log, u32 most_lanes = 8);

// A stash: its name ("stash@{0}"), how long ago it was made, and what git
// called it ("WIP on main: 1a2b3c4 Start").
struct GitStash {
    std::string name, when, subject;
};

// A working tree of the repository (git worktree): where it is, the branch
// it has checked out (empty: a commit, detached), and that commit.
struct GitWorktree {
    std::string path, branch, head;
    bool locked = false, prunable = false;
};

// A submodule: its path, the commit checked out (or wanted), how it stands
// (' ' as the repository wants it, '+' at another commit, '-' not checked
// out yet, 'U' in a conflict), and git's name for that commit.
struct GitSubmodule {
    std::string path, commit, describe;
    char state = ' ';
};

// (GitHunk: githunk.hpp.)

// A diff as `git diff` prints it, read: where each hunk is, by line of the
// text, and the header of the file it belongs to.
struct GitDiff {
    struct Hunk {
        u32 first = 0, last = 0;      // its "@@" line, and one past its last line
        u32 head0 = 0, head1 = 0;     // its file's header: "diff --git" up to the first "@@"
        u32 old_start = 0, new_start = 0;
        u32 old_count = 0, new_count = 0;
    };
    std::vector<Hunk> hunks;
    std::vector<u64> line_off;  // where each line starts, and then the end of the text
    u32 lines() const { return line_off.empty() ? 0 : static_cast<u32>(line_off.size() - 1); }
    // The hunk a line of the diff is in (its "@@" line too), or -1.
    int hunk_at(u32 line) const;
};
GitDiff parse_diff(std::string_view text);
// A diff's colours, where each starts and its style (1 added, 2 taken away,
// 3 a hunk's heading, 4 a file's), for a tab of a diff another program
// wrote (gh's, glab's, which leaves out git's "diff --git" lines).
void diff_colours(std::string_view text, std::vector<u32>* off, std::vector<u8>* style);
// The file a line of `git diff --stat` is of, by its name now: a renamed
// file's is written "old => new" or "src/{old => new}/x.c".
std::string stat_name_now(std::string_view name);
// A patch of the chosen lines of a diff (`chosen` has a flag per line of
// it), for `git apply --cached`: each hunk with a chosen line added or
// taken away, with its other changes left undone. Forwards (staging), a
// line added that is not chosen is left out and one taken away that is not
// is kept, as context; backwards (unstaging, applied with -R) the other way
// about. Empty when no change is chosen.
std::string diff_patch(std::string_view text, const GitDiff& diff, std::span<const u8> chosen, bool reverse);

// The code a diff or a merge tab shows, for its syntax colours: each file's
// lines of one side (as they were, as they are; theirs, the result, yours)
// in a text of their own, as the tab shows them (tabs as spaces, in two
// columns or a merge), each ended by a newline; and which bytes of the
// tab's text are which of them. ("path": the file, from the top of the
// repository; "" where the tab knows it, a merge's.)
struct GitCode {
    std::string path, text;
};
struct GitCodeRun {
    u32 out = 0, len = 0;  // bytes [out, out + len) of the tab's text
    u32 code = 0, at = 0;  // are bytes [at, at + len) of codes[code].text
};

// What a diff tab shows, made on git's thread: the diff, or its hunks in two
// columns side by side (each line beside the one it became, and within a
// changed line what stayed the same muted), with the colours of its text.
struct GitDiffView {
    std::string text;
    // Colours: from each offset on, a style: 1 added, 2 taken away, 3 a
    // hunk's heading, 4 muted (the other headings, line numbers, and in
    // two columns what a changed line kept).
    std::vector<u32> off;
    std::vector<u8> style;
    // Two columns: for each line of the text, the lines of the diff it shows
    // on the left and on the right (~0u: none). Empty for one column, whose
    // lines are the diff's own.
    std::vector<u32> left, right;
    u32 cols = 0;  // two columns: the room they were made for; 0 for one column
    std::vector<GitCode> codes;
    std::vector<GitCodeRun> runs;
};
// The view of a diff: in one column (cols 0) or two, laid out for a text
// area `cols` wide, with tabs `tab_width` apart.
void diff_view(std::string_view text, const GitDiff& diff, u32 cols, u32 tab_width, GitDiffView* out);

// The text the index should hold for a file so that lines [line0, line1)
// of the text now are staged (stage), or go back to the committed text
// (not stage): the rest is left as the index has it. Lines in all three
// are whole lines with their ends.
std::string stage_lines(std::string_view head, std::string_view index, std::string_view now, u32 line0, u32 line1, bool stage);

// A conflicted file merged three ways, from git's three versions of it:
// the base (:1, what both started from), yours (:2, the branch checked
// out) and theirs (:3, what is merged in). The file goes in chunks: lines
// all three have alike; changes only one side made; the same change made by
// both; and conflicts, where both changed the same lines, or lines next to
// each other's, differently. A conflict is taken from theirs, yours or both,
// or is open (the result has it between markers, as git writes it). A
// simple one, where the sides' changes only touch, can have each taken.
struct GitMerge {
    std::vector<std::string> base, yours, theirs;  // their lines, each with its end
    struct Span {
        u32 b0, b1, n0, n1;  // a side's change: the base's lines [b0, b1) became its lines [n0, n1)
    };
    struct Chunk {
        enum Kind : u8 { kSame, kYours, kTheirs, kBoth, kConflict };
        enum Take : u8 { kOpen, kTakeTheirs, kTakeYours, kTakeYoursTheirs, kTakeTheirsYours, kTakeEach };
        Kind kind = kSame;
        Take take = kOpen;
        bool simple = false;
        bool no_base = false;  // a conflict read from markers that leave the ancestor out (conflictread.hpp)
        u32 b0 = 0, b1 = 0, y0 = 0, y1 = 0, t0 = 0, t1 = 0;  // its lines in each
        std::vector<Span> ys, ts;                             // a conflict's: each side's changes in it
    };
    std::vector<Chunk> chunks;
    // What an open conflict's markers say in the result, and whether the
    // base's lines are between them too (as git's diff3 and zdiff3 styles
    // have them): the file's own markers, where it has any.
    std::string yours_name = "yours", theirs_name = "theirs", base_name = "base";
    bool base_markers = false;
    // What each side is, for its column's title ("": only Theirs and Yours):
    // the commits a rebase stopped between, where the two are the other way around.
    std::string yours_is, theirs_is;
    u8 encoding = 0;  // the file's, which the result is written in (merge_as_text)
    u32 open() const;  // conflicts not resolved
    std::vector<std::string> lines_of(const Chunk& c) const;  // the result's lines for it
    std::string result() const;
};
GitMerge merge3(std::string_view base, std::string_view yours, std::string_view theirs);
// A conflict's changes on each side (ys, ts), worked out from its lines of
// the three, and whether it is a simple one.
void merge_changes(const GitMerge& m, GitMerge::Chunk& c);
// The merge laid out in three columns, theirs, the result and yours, or in
// four, the base before them, each as wide as the others in `cols` (long
// lines carried on below), the chunks beside each other a row apart; the colours as a diff view's (1: what the result has
// of a change, 2: an open conflict, 3: the titles, 4: muted); and the chunk
// each row is of (~0u: the titles).
struct GitMergeView {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<u32> chunk_of_row;
    std::vector<GitCode> codes;  // theirs, the result, yours, the base
    std::vector<GitCodeRun> runs;
};
void merge_view(const GitMerge& m, u32 cols, u32 tab_width, GitMergeView* out, bool base = false);

// Who last changed each line.
struct GitBlame {
    struct Commit {
        std::string hash, author, summary;
        i64 time = 0;  // seconds since 1970; 0 for lines not committed yet
        std::string path;           // the file's name in that commit
        std::string previous;       // its parent the line is blamed past to, whole ("": it came in with the first commit)
        std::string previous_path;  // and the file's name there
    };
    std::vector<Commit> commits;
    std::vector<u32> lines;  // per line of the text, an index into commits
    std::vector<u32> orig;   // per line, its line (from 1) in that commit's version of the file
};

// A line for .gitignore that leaves out this one file or folder (`path`
// from the top of the repository; a folder's ends with its slash) and no
// other: anchored at the top, with the characters a pattern takes as
// wildcards (* ? [ ] \) and trailing spaces escaped. "" for a name no
// line can hold (one with a newline in it).
std::string gitignore_line(std::string_view path);
// The names of the remotes in `git config --get-regexp ^remote\.` output,
// and remote.pushDefault.
void parse_remotes(std::string_view config, std::vector<std::string>* remotes, std::string* push_default);

// What git prints, read. (Separate from running it, so that tests can.)
GitStatus parse_status(std::string_view porcelain_v2_z);
std::vector<GitBranch> parse_branches(std::string_view text, std::vector<std::string>* tags = nullptr);
std::vector<GitCommit> parse_log(std::string_view text);
std::vector<GitStash> parse_stashes(std::string_view text);
std::vector<GitWorktree> parse_worktrees(std::string_view porcelain);
std::vector<GitSubmodule> parse_submodules(std::string_view status);
bool parse_blame(std::string_view porcelain, GitBlame* out);

// A number per line of a text, equal for equal lines. A last line without a
// newline counts; the nothing after a final newline does not.
std::vector<u64> line_hashes(std::string_view text);
std::vector<u64> line_hashes(std::span<const Piece> pieces);
// The runs of lines in `now` that differ from `base` (Myers' algorithm).
// Texts too far apart to be worth comparing come back as one modified run.
std::vector<GitHunk> diff_lines(std::span<const u64> base, std::span<const u64> now);
// Where a line of `base` is in `now` (`changes`: diff_lines' of the two; both
// from 0): -1 if it is not there as it was.
i64 line_now(std::span<const GitHunk> changes, u64 line);
// A formatter's text kept only where it changes lines that differ from
// the committed text (format.changed_lines): the edits to `now` that make
// those of its runs of changes that touch a line changed since `base`, each
// whole lines of `now` (bytes [start, end)) given the formatted lines.
struct LineEdit {
    u64 start = 0, end = 0;
    std::string text;
};
std::vector<LineEdit> changed_line_edits(std::string_view base, std::string_view now, std::string_view formatted);
// The same, kept only within lines `first` to `last` of `now` (from 0): a
// selection formatted by what formats whole files alone.
std::vector<LineEdit> line_edits_within(std::string_view now, std::string_view formatted, u32 first, u32 last);

// `git ARGS` in a repository (here, or on the machine it is on; a Jujutsu
// one's commits too), run to its end by whoever asks: a worker's call, for
// what does not go through Git's own threads (a commit's tree: gittree.hpp).
GitRan git_ran(const std::string& root, const std::vector<std::string>& args, std::string_view input = {}, std::stop_token stop = {});

// Git in a folder that is not trusted (trust.hpp) runs none of the programs
// the folder's own .git/config and hooks name: a tarball or ZIP can carry a
// .git whose core.fsmonitor runs at the first `git status`, and git's
// safe.directory does not stop it (the files are the user's). The app says
// which folders are not trusted; with none said (the tests, the benchmark),
// every folder is.
void git_trust_check(std::function<bool(const std::string& root)> held_back);
bool git_held_back(const std::string& root);
// What git is given in a folder that is not trusted: fsmonitor and
// hooks off, ext:: transports refused, and every setting `config_z` (`git
// config --list --show-scope -z` there) shows the folder itself sets
// (local, worktree) that runs a program (a pager, an editor, ssh, a
// credential helper, diff and merge drivers, filters, a signing program,
// git-upload-pack ...) set back to the user's own (global, system) value,
// else to none.
struct GitSetting {
    std::string key, value;
};
std::vector<GitSetting> git_guard_settings(std::string_view config_z);
// Those as git's first words: `-c KEY=VALUE`, or for a key with a '=' in it
// (a URL's), which `-c` would cut short, --config-env (git 2.31 and later)
// with its value in a variable, added to `env` ("NAME=value"). Without them
// in its environment, or an older git, git stops and says so.
std::vector<std::string> git_guard_words(std::span<const GitSetting> settings, std::vector<std::string>* env = nullptr);
// Those for a folder: none where it is trusted; else as git there says its
// settings are (asked, and kept a little while). Here only: for another
// machine's, what is always set (Git's own worker asks there itself).
std::vector<std::string> git_guard(const std::string& program, const std::string& root);
// The same as a shell's words to put first ("" where it is trusted): git's
// GIT_CONFIG_COUNT settings exported (git 2.31 and later), for every git
// the shell runs, a program's (gitleaks', pre-commit's) too.
std::string git_guard_sh(const std::string& root);
// The same for a program a script runs in `folder`: git's own words put
// first, for the folder it works in (its -C); any other program's git by
// its environment (`env`, "NAME=value" each).
void git_guard_program(std::vector<std::string>* argv, std::vector<std::string>* env, const std::string& folder);
// The folder a git command run in `folder` works in: that, moved by each -C.
std::string git_folder(const std::vector<std::string>& argv, const std::string& folder);

// A file's path from the top of a repository ("": not in it). (Git names
// the top by its real path: so is a file here.)
std::string path_in_repo(const std::string& root, std::string full);

// A path as the repository's machine names it: one there is given without
// its "ssh://host" (git runs there), one here as it is; "" when it is on
// another machine than the repository.
std::string path_for_repo(const std::string& root, const std::string& path);
// That path as git takes it after a "--": itself and no other, where git
// would read it as a pattern ("a[1].txt" is a1.txt's too).
std::string git_pathspec(const std::string& path);

// A file read to be merged, and written over by the merge: the whole of it
// (not there: no text), or false and why.
[[nodiscard]] bool merge_file_read(const std::string& path, std::string* text, std::string* why);
// That file and the versions merged into it, each as the editor has a
// file's text: in UTF-8, from the encoding its bytes are in. The encoding of
// the file (encoding.hpp), which the merge is written back in: where it is
// all ASCII, that of the first version that is not.
u8 merge_as_text(std::string* file, std::initializer_list<std::string*> versions);

struct GitResult {
    u32 kind = 0;
    bool ok = false;
    bool elsewhere = false;     // a command not run: it was asked of a repository no longer the one worked in
    u64 doc = 0, revision = 0;  // which document it is about, and which state of its text
    u64 generation = 0;         // kHunks, kBlame: the generation of the snapshot it was worked out from (Buffer::current)
    std::string label;          // an action: what it was ("Push")
    std::string text;           // output, or what went wrong
    GitStatus status;
    std::vector<GitBranch> branches;
    std::vector<GitCommit> log;
    std::string log_of;                // kStatus: the branch the log is of (empty: the one checked out; "--all": every one)
    std::string log_find;              // and what it was searched for (empty: none)
    bool log_more = false;             // and there may be more of it than is listed (log_more())
    std::vector<std::string> tags;     // newest (by version) first
    std::vector<GitStash> stashes;
    std::vector<GitWorktree> worktrees;    // kStatus: every working tree, this one first
    std::vector<GitSubmodule> submodules;  // and the submodules
    std::vector<GitHunk> hunks;
    bool tracked = false;  // kHunks: the file has a committed version to compare with
    std::shared_ptr<const std::string> base;  // kHunks: that committed text (what a hunk took the place of, and goes back to)
    std::shared_ptr<GitBlame> blame;
    // kView: the diff as git printed it, read, and as the tab shows it.
    std::shared_ptr<const std::string> source;
    std::shared_ptr<const GitDiff> diff;
    std::shared_ptr<GitDiffView> view;
    std::shared_ptr<GitMerge> merge;  // kMerge (base: the file as it was read for it; text: "markers", "afresh": Git::merge)
};

class Git {
public:
    enum : u32 {
        kStatus = 1,  // status, branches and history, read afresh
        kAction,      // a command that changes something has finished
        kHunks,       // a document's changed lines
        kBlame,
        kText,        // the output of a command, for showing in a tab
        kView,        // a diff for a tab: read, and laid out (see diff_view)
        kMerge,       // a conflicted file's three versions, merged (merge3)
    };
    // What a refresh reads besides the status (refresh()).
    enum : u32 {
        kRefreshIgnored = 1,  // what .gitignore leaves out, listed again (files may have come or gone)
        kRefreshAll = 2,      // everything read afresh, the index's record of the files brought up to date first (a refresh by hand)
    };
    using Result = GitResult;

    Git();
    Git(const Git&) = delete;
    Git& operator=(const Git&) = delete;
    ~Git();

    // Called on a worker thread whenever poll() has something. (There are
    // two: one reads, the other runs what changes the repository and what
    // goes to a server, so that a push waiting on the network or on a
    // password does not hold up the changed lines, blame or a status.)
    void set_notify(std::function<void()> fn);
    // The folder whose repository this is about (the repository may start
    // above it). Asks for a status.
    void open(const std::string& dir);
    // The status read again: the refs, history, stashes and submodules
    // only where what they come from has changed; what .gitignore leaves
    // out with kRefreshIgnored (or when .gitignore or the branch changed);
    // everything with kRefreshAll.
    void refresh(u32 how = 0);
    // Runs `git ARGS` in the repository, then reads the status again.
    // (The repository the last status polled is of: where another has been
    // opened by its turn, it is not run, and its result says so (elsewhere).
    // So too text() and steps().)
    // `input` goes to its standard input.
    void run(std::vector<std::string> args, std::string label, std::string input = {});
    // Stops the command that is running, if it is one started by run().
    void cancel();
    // Compares a document with its committed version, as the working tree
    // would have it (git's filters: line ends, LFS, working-tree-encoding).
    // `path` is the file's full path (in a submodule, or a repository
    // nested in this one, compared with that one's); the snapshot is the
    // text as it is now, in UTF-8 (its generation is the result's, which
    // is dropped if the document has changed since: Buffer::current);
    // `encoding` the one its file is in (encoding.hpp's Encoding: 0
    // UTF-8), which the committed text is read from.
    void hunks(u64 doc, u64 revision, const std::string& path, BufferSnapshot snap, u8 encoding = 0);
    void blame(u64 doc, u64 revision, const std::string& path, BufferSnapshot snap, u8 encoding = 0);
    // The blame of a file as a commit has it (`rev`; `rel`: its name there,
    // from the top of the repository), not as a document's text is.
    void blame_at(u64 doc, u64 revision, const std::string& rev, const std::string& rel);
    // The output of `git ARGS`, for a tab.
    void text(u64 doc, std::vector<std::string> args, std::string label);
    // Several git commands one after another, what a feature does with them
    // run on git's thread (kText, for `doc`: what it said). `changes`: they
    // change the repository, so they wait their turn with what else does,
    // and the status is read again after them.
    void steps(u64 doc, GitSteps fn, std::string label, bool changes);
    // A diff for a tab (kView): the output of `git ARGS` read and laid out
    // as diff_view() does; or, with `source`, that diff laid out again
    // (git is not run).
    void view(u64 doc, std::vector<std::string> args, std::shared_ptr<const std::string> source, u32 cols, u32 tab_width);
    // Stages lines [line0, line1) of a document's text as it is (saved or
    // not), or puts them back in the index as they were committed: the
    // index is written with git's own plumbing, not through a patch.
    // Reported as an action, then a status. The text is copied: what becomes
    // of the document (forget()) does not stop it.
    void stage(u64 doc, const std::string& path, std::span<const Piece> pieces, u32 line0, u32 line1, bool stage, std::string label, u8 encoding = 0);
    // A conflicted file's three versions from the index (`path`: its full
    // path), merged, or the file's own markers where it was edited since
    // or git has no conflict there (kMerge, for the document `doc`; its
    // text is "markers" then; "afresh" where the file was settled by hand,
    // no marker left, and the merge is git's without that).
    void merge(u64 doc, const std::string& path);
    // The branch whose commits a status lists (empty: the one checked out;
    // "--all": every branch's).
    void log_of(const std::string& branch);
    // Those of its commits a status lists: whose message or author has this
    // in it (any case), or that changed it, a path; empty: all.
    void log_find(const std::string& text);
    // A hundred commits more of it than the status lists now (History
    // scrolled to its end).
    void log_more();
    // Whether blame passes over the commits a repository's
    // .git-blame-ignore-revs names (git.blame_ignore_revs).
    void set_blame_ignore_revs(bool on);

    // A document is about to go, or its text to be replaced: nothing asked
    // about it may still be reading that text when this returns. Git running
    // for it is stopped, not waited for.
    void forget(u64 doc);
    // Git is running for that document now (its committed text, its blame).
    bool working_on(u64 doc) const;

    std::vector<Result> poll();
    // What run() (or stage()) is doing right now ("Push"), or empty.
    std::string busy() const;
    // Nothing queued and nothing running.
    bool idle() const;

private:
    struct Worker;
    std::shared_ptr<Worker> w_;
};

// One entry of the reflog: the commit HEAD was at, and what moved it there
// ("commit: Fix the parser", "rebase (finish): returning to refs/heads/main",
// "checkout: moving from main to side").
struct GitReflog {
    std::string full, hash, when, what;
};

// `git reflog --format=%H%x1f%h%x1f%gd%x1f%gs` (%gd with --date=relative: "HEAD@{3 minutes ago}").
std::vector<GitReflog> parse_reflog(std::string_view text);

// Commits as `git log --format=%h %s` lists them, a few by name and the
// rest counted ("abc1234 Fix it, def5678 Start and 3 more").
std::string some_commits(std::string_view text, size_t* count);

// What points at a commit, from git's decoration ("HEAD -> main,
// origin/main, origin/HEAD, tag: v1"): the branch checked out, others, the
// server's (its HEAD left out) and tags.
struct GitRef {
    std::string name;
    bool head = false, remote = false, tag = false;
};
// The refs a decoration names, in its order.
std::vector<GitRef> refs_of(std::string_view s);

}  // namespace blit

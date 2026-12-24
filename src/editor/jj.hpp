#pragma once
// Jujutsu, by running the `jj` program: what blit asks of it and how its
// answers are read (jj.cpp). Every question has a template of its own, so
// that what jj prints does not depend on the user's settings, and is read
// here into what the Git tab shows of any repository (git.hpp's GitStatus,
// GitCommit, GitBlame). Git's worker (git.cpp) runs the program, on its own
// threads; what is here takes a function that does (JjRun), so that the
// tests can answer in jj's place.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "git.hpp"

namespace blit {

// The least version of jj blit works with (0.38, February 2026: the first
// that pushes a new bookmark without an option later versions took away).
inline constexpr int kJjLeast = 38;

struct JjVersion {
    int major = 0, minor = 0;
    bool read = false;  // (false: what was printed names no version)
    bool enough() const { return read && (major > 0 || minor >= kJjLeast); }
};
JjVersion parse_jj_version(std::string_view text);  // "jj 0.48.0-1234abc"

// What a run of jj gave: its exit status (127 or less than 0: it did not
// run), what it printed, and what it said beside it.
struct JjRan {
    int code = -1;
    std::string out, err;
};
// Runs jj with these arguments at the top of the repository, and waits for
// it. Called from several threads at once.
using JjRun = std::function<JjRan(const std::vector<std::string>& args)>;

// The words of every jj blit runs: the program and the options all of them
// get, then its own arguments. `held_back`: in a folder that is not trusted
// (git.hpp's git_trust_check), with every setting of the repository's own
// that names a program set to none.
std::vector<std::string> jj_words(const std::string& program, const std::vector<std::string>& args, bool held_back);

// A file as jj's arguments name it, whatever characters it has and
// whichever folder jj runs in: root-file:"src/a b.c".
std::string jj_file(std::string_view rel);
// A bookmark or tag as a revision ("main"; "main"@"origin" for a server's,
// `remote`), quoted so that no character of it is an operator; and as a
// pattern that is that name and no other (exact:"main").
std::string jj_symbol(std::string_view name, bool remote = false);
std::string jj_exactly(std::string_view name);
// A revision somebody typed or picked: left as it is where jj can read it
// (a change's or a commit's id, @, @-, main@origin, any expression), else quoted.
std::string jj_rev(std::string_view text);

// The heading of a change in a diff tab, as git's `show` and `log` print
// it ("commit ID", "Author:", "Date:", the description indented), with its
// change id: for jj show, and (each with an empty line before it) jj log.
std::string jj_heading(bool in_log);

// ---------------------------------------------------------------- what the tab shows

struct JjRepo {
    std::string root;
    bool colocated = false;  // git's own folder is beside it: git's commands work there too
    JjVersion version;
    std::string auto_track;  // snapshot.auto-track: which new files a change takes by itself ("all()": every one)
    bool crlf = false;       // files have CRLF line ends in the folder, LF in the repository (working-copy.eol-conversion)
};

struct JjAsk {
    std::string log_of;    // the bookmark History shows ("": the changes in work and what they are on; "--all": every one)
    std::string log_find;  // what it is searched for
    bool find_file = false;  // and that names a file there is
    u32 log_most = 100;
    bool snapshot = true;  // jj takes the files as they are now into the change first (not while another command of blit's changes it)
};

struct JjRead {
    bool ok = false;
    std::string error;
    std::string op;  // the operation the repository was at
    GitStatus status;
    std::vector<GitBranch> branches;
    std::vector<GitCommit> log;
    std::vector<std::string> tags;
    std::string log_of;
    bool log_more = false;
};
// Everything the tab shows. `last`: what the last one gave, whose history,
// bookmarks and tags are given again where no operation has happened since
// and the same is asked for (`last_ask`).
JjRead jj_read(const JjRun& run, const JjRepo& repo, const JjAsk& ask, const JjRead* last = nullptr, const JjAsk* last_ask = nullptr);

// The pieces of it, as jj's answers to the templates here are read.
bool parse_jj_change(std::string_view text, GitStatus* out);
std::vector<GitCommit> parse_jj_log(std::string_view text, i64 now);
struct JjBookmark {
    std::string name, remote;  // remote "": the one here
    bool present = false, conflict = false, tracked = false;
    u32 ahead = 0, behind = 0;  // of a server's: the commits it has that the one here does not, and the other way
    std::string commit;
};
std::vector<JjBookmark> parse_jj_bookmarks(std::string_view text);
// The files `jj status` lists as not tracked.
std::vector<std::string> parse_jj_untracked(std::string_view status);

// ---------------------------------------------------------------- undoing

// One operation of jj's record of them (jj op log), the newest first.
struct JjOp {
    std::string id, parent;
    bool snapshot = false;  // jj took the files as they were into the change: an edit, not an action
    bool kept = false;      // blit put back edits after an undo (jj_undo)
    i64 time = 0;
    std::string what;       // "new empty commit", "undo: restore to operation 1a2b..."
};
std::vector<JjOp> parse_jj_ops(std::string_view text);
// What Undo and Redo would take back or do again, from that record: the
// last action still in effect, and the last one undone with nothing done
// since. Undos made in a terminal (jj undo, jj redo, jj op restore) count.
// null: nothing. (Pointers into ops.)
struct JjUndo {
    const JjOp* undo = nullptr;
    const JjOp* redo = nullptr;
};
JjUndo jj_undo_of(const std::vector<JjOp>& ops);
// An operation in a few words, its long ids cut ("rebase commit 1a2b3c4d and descendants").
std::string jj_op_words(std::string_view what);
// Undoes the last action (or does the last one undone again), and keeps
// every edit made to a file since: jj's own undo would undo the edits
// first, one press each, and take them out of the files. What was done is
// said in *said; false with why it was not.
bool jj_undo(const JjRun& run, const JjVersion& version, bool redo, std::string* said);

// ---------------------------------------------------------------- one file

// The text of a file that its changes are compared with: as the parent has
// it, or, where the change has several, those merged. False if it has none.
bool jj_base(const JjRun& run, std::string_view rel, bool crlf, std::string* out);
// Who changed each line of a file last, as revision `rev` has it ("@": the
// change in work); `now` (null: that revision's own text) is the text to
// say it of, whose lines that are not in it are not in a change yet.
bool jj_blame(const JjRun& run, const std::string& rev, std::string_view rel, const std::string* now, GitBlame* out, std::string* error);
bool parse_jj_annotate(std::string_view text, std::string_view rel, GitBlame* out, std::string* content);
// The old side of a file's whole diff (jj diff --git with every line as context).
bool diff_old_side(std::string_view diff, std::string* out);
// A conflicted file's three versions: its text with git's conflict markers
// (the common ancestor's lines between them too) taken apart. False where
// it has none, or has a conflict of more than two sides.
bool split_conflicts(std::string_view text, std::string* base, std::string* yours, std::string* theirs);
bool jj_conflict(const JjRun& run, std::string_view rel, bool crlf, std::string* base, std::string* yours, std::string* theirs, std::string* error);

}  // namespace blit

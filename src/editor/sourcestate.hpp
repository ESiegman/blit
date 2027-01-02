#pragma once
// Which commit a run's sources were. A build is mostly run before its
// change is committed: what it measured is then not the commit checked
// out's but the next one's. So a run notes what was changed as it began
// (source_state_read: the commit checked out, and each changed file's
// content by git's own hash), and once a later commit holds just those
// contents, the run was of that commit (source_state_commit). And the
// history those commits are in, with each one's parents. Git is run by the
// function given (`args`, what it reads; its exit status), so that this
// knows nothing of where git is or how far its folder is trusted.
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

using GitRunner = std::function<int(const std::vector<std::string>& args, std::string_view input, std::string* out)>;

struct SourceState {
    struct File {
        std::string path;  // from the repository's top
        std::string blob;  // its content's hash, as git's ("": gone; "?": it could not be told)
        bool tracked = true;
        bool operator==(const File&) const = default;
    };
    bool known = false;     // (false: not in git, or too much was changed to say)
    std::string base;       // the commit checked out
    std::vector<File> changed;  // each file that differs from it, and those git does not track
    std::vector<std::string> left;  // (SourceRead::kEvery: those git does not track that are not in `changed`, too large or no plain files)
    // Whether the sources were that commit's: nothing tracked was changed
    // but what no build reads (documents, pictures, blit's own .blit).
    bool clean() const;
};

// Read in the repository `top` is the top of (a worker's call). kSources:
// what says which commit it was; kEvery: what a copy of the folder needs,
// the files git does not track and no build reads among them.
enum class SourceRead : u8 { kSources, kEvery };
SourceState source_state_read(const std::string& top, const GitRunner& git, SourceRead which = SourceRead::kSources);
// What was changed put into `to`, a checkout of the same commit: each file
// copied as it is in `top` now, one that is gone taken away. Only in `to`,
// whatever links it has. A submodule's own changes are not its files: left
// to who copies that. False, and why.
[[nodiscard]] bool source_state_copy(const std::string& top, const SourceState& s, const std::string& to, const std::stop_token& stop, std::string* why);
// When any of its changed files was last written (seconds since 1970; 0: none is there).
i64 source_state_written(const std::string& top, const SourceState& s);
std::string source_state_json(const SourceState& s);
bool source_state_parse(std::string_view json, SourceState* s);

struct HistoryCommit {
    std::string hash, author, subject;
    i64 at = 0;  // committed (seconds since 1970)
    std::vector<std::string> parents;
};
// The commits HEAD and `also` have, each before its parents (at most 20,000).
std::vector<HistoryCommit> history_read(const GitRunner& git, const std::vector<std::string>& also);
std::vector<HistoryCommit> history_parse(std::string_view log);  // (what git log says, as history_read asks it)

// The first commit after `s.base` whose files are as `s` had them ("": none
// yet). It is looked for in the 40 commits nearest to the base.
std::string source_state_commit(const SourceState& s, const std::vector<HistoryCommit>& history, const GitRunner& git);

// Which files each of these commits changed (against its first parent).
std::vector<std::vector<std::string>> commits_files(const GitRunner& git, const std::vector<std::string>& commits);

}  // namespace blit

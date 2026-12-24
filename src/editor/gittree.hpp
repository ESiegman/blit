#pragma once
// A commit's files as a tree to browse (treehost.hpp's "git://REV@REPOSITORY/"
// addresses) without checking it out: its names from `git ls-tree`, read once,
// and each file's bytes from `git cat-file` when it is asked for. A search
// lets `git grep` say which files are worth reading. All through a function
// that runs git (gitrun.hpp), where the repository is.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "gitrun.hpp"
#include "treehost.hpp"

namespace blit {

// `git ls-tree -r -t -z`'s records: mode, type, hash and path of each.
struct GitTreeEntry {
    enum Kind : u8 { kFile, kProgram, kLink, kFolder, kModule };
    Kind kind = kFile;
    std::string_view hash, path;  // (of the text given)
};
std::vector<GitTreeEntry> git_tree_read(std::string_view z);

// `git cat-file --batch`'s and `--batch-check`'s answer, an object at a
// time: its hash, its size and (batch: `bodies`) its bytes; false at the
// end, or at what is no such answer. One git does not have: `missing`.
struct GitObjectAt {
    std::string_view hash, bytes;
    u64 size = 0;
    bool missing = false;
};
bool git_object_next(std::string_view* out, bool bodies, GitObjectAt* o);

// Runs git in the address's repository, till it ends or is stopped.
using GitTreeCaller = std::function<GitRan(const std::vector<std::string>& args, std::string_view input, std::stop_token stop)>;
std::shared_ptr<TreeHost> git_tree(const std::string& repo, const std::string& rev, GitTreeCaller git);

}  // namespace blit

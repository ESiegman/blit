#pragma once
// Git LFS: a pointer file (what a checkout leaves for a file LFS keeps
// when it was not fetched: "version https://git-lfs.github.com/spec/v1",
// its oid and size), `git lfs ls-files --long` (each tracked file's oid,
// fetched or not, and path) and `git lfs locks --json` (who holds which
// file) read, and all of it as Markdown.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct LfsPointer {
    std::string oid;  // "sha256:4d7a..."
    u64 size = 0;
};
// A file's first bytes (an LFS pointer is under 200): whether it is one.
bool lfs_pointer(std::string_view head, LfsPointer* out);
// A file here (its first KiB read): whether it is one.
bool lfs_pointer_here(const std::string& path, LfsPointer* out);

// A file's path as `git lfs pull --include` takes it, which is a list of
// patterns with commas between them: what would be read as more than itself
// ("[", "*", a comma, a space at an end) written "?", any one character.
std::string lfs_include(std::string_view rel);

struct LfsFile {
    std::string oid, path;
    bool here = false;  // fetched ('*'), or a pointer ('-')
};
std::vector<LfsFile> lfs_ls_files(std::string_view out);

struct LfsLock {
    std::string id, path, owner, locked_at;
};
std::vector<LfsLock> lfs_locks(std::string_view json_text);

// "4.0 MiB"
std::string lfs_size(u64 bytes);
std::string lfs_markdown(const std::vector<LfsFile>& files, const std::vector<LfsLock>& locks, bool locks_read, const std::string& locks_why);

}  // namespace blit

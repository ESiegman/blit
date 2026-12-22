#pragma once
// The compile times of builds that have ended, kept at the commit checked
// out (compiletimes.hpp): the build folders Ninja wrote its log in, under a
// project's, found and read. A worker's calls: files are read, and the
// project's state.db written.
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

// The folders under `dir` (it too; three folders in at most) with Ninja's
// log in them, written since `since` (seconds since 1970), the last written
// first.
std::vector<std::string> ninja_build_dirs(const std::string& dir, i64 since = 0);

// The compiles of the last build in `build`, kept in the state of the
// project at `root` at its commit.
void compile_times_keep(const std::string& root, const std::string& build);

}  // namespace blit

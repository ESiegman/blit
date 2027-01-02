#pragma once
// Git asked about a project's sources on a worker of blit's own, for what
// keeps something at their commit (an FPGA build: appfpgakeep.hpp; a build's
// program: keptbuilds.hpp): the repository, git run in it with a folder not
// trusted kept from running anything of its own (git_guard), and which
// commit's the sources of a run were. Workers' calls.
#include <stop_token>
#include <string>

#include "common.hpp"
#include "sourcestate.hpp"

namespace blit {

// The repository `dir` is in, its top ("": none here).
std::string repository_of(const std::string& dir);
// Git run in it (null: no git here, or no repository).
GitRunner git_of(const std::string& top, std::stop_token stop = {});

// The sources a run in `dir` that started at `started` read, as they are
// now: not known where one of them, or the commit checked out, has changed since.
SourceState run_sources(const std::string& dir, i64 started, std::stop_token stop = {});

}  // namespace blit

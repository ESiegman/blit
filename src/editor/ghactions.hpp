#pragma once
// GitHub Actions workflows written here: actionlint's findings as a
// compiler's ("FILE:LINE:COL: error: ..."), so that they are Problems rows,
// and a workflow's jobs, read from its YAML, for act to run one on this
// machine (in Docker) before it is pushed.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct WorkflowJob {
    std::string id;       // the key under jobs:
    std::string name;     // its name:, else ""
    std::string runs_on;  // its runs-on:, as written ("ubuntu-latest", "${{ matrix.os }}", "[self-hosted, linux]")
    u32 line = 0;         // (from 1) where its key is
};
// The jobs a workflow file has, in the order it lists them.
std::vector<WorkflowJob> workflow_jobs(std::string_view yaml);
// Whether act can run a job that runs on this: Linux runners (ubuntu-*,
// a matrix or an expression it may make one of); not macos-*, windows-*.
bool act_can_run(std::string_view runs_on);
// actionlint, its findings one a line as a compiler's errors, its colours off.
std::string actionlint_command();
// act running JOB of the workflow file FILE (relative to the repository):
// with no .actrc of the user's or the project's, the runner images given
// (act's "medium" ones), so that act does not stop to ask for them.
std::string act_command(const std::string& file, const std::string& job);

}  // namespace blit

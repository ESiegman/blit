#pragma once
// Where a program's pipeline slots went, from `perf stat -j -M ...`: AMD's
// PipelineL1 and PipelineL2 metrics (Zen 4 and 5: frontend bound, bad
// speculation, backend bound, retiring, SMT contention, and each split in
// two) or Intel's TopdownL1 and TopdownL2 (tma_*), as a tree of shares.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TopdownShare {
    std::string name;   // as the tree says it: "Backend bound", "memory"
    double percent = 0;
    int level = 1;      // (1 a top one, 2 a part of the one above it)
};

// The shares in perf stat's JSON lines, the top ones largest first, each
// with its parts after it. Empty: none of these metrics in it.
std::vector<TopdownShare> topdown_read(std::string_view perf_json);
// The tree as lines ("Backend bound      91.5%  ███████"), and one line of it
// ("backend bound 91.5% (memory 58.3%, CPU 33.2%) · retiring 8.3% · ...").
std::vector<std::string> topdown_lines(const std::vector<TopdownShare>& shares);
std::string topdown_summary(const std::vector<TopdownShare>& shares);
// The shell that runs a program (a shell word) with its arguments (shell
// words) once under perf stat with the groups this CPU's perf knows, AMD's
// first. It prints "blit: no perf", "blit: no top-down metrics", or
// "blit: groups G" and perf's lines, then "blit: said " and the first line
// of what was said on the error stream, where there was one.
std::string topdown_script(const std::string& program, const std::string& args);
// That line ("": none): why there are no shares, where there are none.
std::string topdown_said(std::string_view out);

}  // namespace blit

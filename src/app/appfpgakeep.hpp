#pragma once
// An FPGA build kept at the commit of its sources (appfpgakeep.cpp): what
// the features that show and follow a build share. Workers' calls.
#include <stop_token>
#include <string>

#include "fpgahistory.hpp"
#include "moduleuse.hpp"
#include "sourcestate.hpp"

namespace blit {

struct FpgaResults;

// The repository `dir` is in, its top ("": none here).
std::string repository_of(const std::string& dir);
// Git run in it (null: no git here, or no repository).
GitRunner git_of(const std::string& top, std::stop_token stop = {});

// The sources a run in `dir` that started at `started` read, as they are
// now: not known where one of them, or the commit checked out, has changed since.
SourceState run_sources(const std::string& dir, i64 started, std::stop_token stop = {});

// A file's modules (a report, a netlist), taken in place of `best`'s where
// it says as much of them or more.
bool modules_take(std::string_view text, ModuleUse* best);
// The largest file read for them: a flattened design's netlist is large.
inline constexpr u64 kNetlistBytes = u64{512} << 20;

// The run's numbers and modules kept in the project's state.db (true: they were).
bool fpga_run_keep(const std::string& root, const std::string& task, SourceState sources, const FpgaResults& r, const ModuleUse& modules);

}  // namespace blit

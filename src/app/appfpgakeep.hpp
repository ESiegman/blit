#pragma once
// An FPGA build kept at the commit of its sources (appfpgakeep.cpp): what
// the features that show and follow a build share. Workers' calls.
#include <string>

#include "fpgahistory.hpp"
#include "moduleuse.hpp"
#include "sourcegit.hpp"
#include "sourcestate.hpp"

namespace blit {

struct FpgaResults;

// A file's modules (a report, a netlist), taken in place of `best`'s where
// it says as much of them or more.
bool modules_take(std::string_view text, ModuleUse* best);
// The largest file read for them: a flattened design's netlist is large.
inline constexpr u64 kNetlistBytes = u64{512} << 20;

// The run's numbers and modules kept in the project's state.db (true: they were).
bool fpga_run_keep(const std::string& root, const std::string& task, SourceState sources, const FpgaResults& r, const ModuleUse& modules);

}  // namespace blit

#pragma once
// Batch jobs on HTCondor: the scheduler (slurm.hpp) that runs condor_submit,
// condor_q, condor_rm and condor_history, and what those print, read. The
// jobs of one submit are a cluster ("7"), each a process of it ("7.0").
#include <memory>
#include <string>
#include <vector>

#include "slurm.hpp"

namespace blit {

std::unique_ptr<Scheduler> condor_scheduler();

// (The parts that read what HTCondor's programs print, for the tests; what a
// login shell's files print before it is passed over.)
// condor_q's or condor_history's -json: false when it is not that. (With no job they may print nothing.)
bool condor_parse_json(const std::string& text, std::vector<SchedJob>* out);
// condor_submit -terse's "7.0 - 7.9": the cluster's number; "" when it did not say one.
std::string condor_parse_submit(const std::string& text);
// RUNNING -> R, IDLE -> I, as condor_q says them.
std::string condor_short_state(const std::string& state);
bool condor_live(const std::string& state);
// A cluster's jobs as one: how it does while one is in the queue, else how it ended, the first that did not complete (its id the cluster's, for several).
SchedJob condor_one(const std::vector<SchedJob>& jobs);

}  // namespace blit

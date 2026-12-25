#pragma once
// Nsight Systems' files opened (tracensys.cpp reads what is in them): a
// report's SQLite export found, or made by nsys where the file is; and the
// other ranks of the same run, found by their files' names.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "tracereaders.hpp"

namespace blit {

bool is_nsys_path(std::string_view path);  // .nsys-rep, .qdrep: a report

// The names among a folder's that differ from `name` only in their numbers
// (run_rank0.sqlite, run_rank1.sqlite), in the order of those: one run's
// ranks, or many runs' files (which their times tell). Not nsys's own
// default names (report1, report2: one run after another).
std::vector<std::string> nsys_rank_names(const std::vector<std::string>& names, const std::string& name);

// The shell script that has nsys export a report ($1 the file, $2 the name of
// what it makes, $3 the folder for it, none: blit's cache there), found on
// the PATH or where NVIDIA's packages put it; it prints the export's path.
// It says on its error output what it could not do, and ends with 127 where
// there is no nsys.
std::string nsys_export_script();

// A report, or an export of one, read into a trace with the other ranks of
// its run. A worker's call.
bool read_nsys_files(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why);

}  // namespace blit

#pragma once
// Which lines of an HDL design ran, as the simulators' coverage says it:
// Verilator's coverage.dat (its line and branch points), Questa's statement
// report as XML, Xcelium's block report (IMC's), VCS's modinfo.txt (urg's),
// and the UCIS standard's XML. Several runs are put together, and the files
// found where they are here: a report made on another machine has its paths.
// Knows no window. (Functional coverage: svcov.hpp.)
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// By file as the report names it: each line that has code, and whether it ran.
using CovLines = std::map<std::string, std::map<u32, bool>>;

// What a report says of lines put into `into`: false if it says nothing.
bool cov_lines_read(std::string_view text, CovLines* into);

// A report's path here: itself if it is one of `files` (whole paths), else
// the one of them that ends in the most of the same folders and name, if
// just one does; "" none.
std::string cov_local_path(const std::string& path, const std::vector<std::string>& files);

}  // namespace blit

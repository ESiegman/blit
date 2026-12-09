#pragma once
// The tests a change touches (pytest-testmon's idea, by the files that
// depend on each other rather than by the lines a run executed): the
// files changed, a C or C++ source's own header with it (foo.cpp's
// foo.hpp, which is what a test includes), and every file that includes
// or imports one of them, however indirectly. The tests defined in those
// files are the ones to run.
#include <string>
#include <vector>

#include "archmodel.hpp"

namespace blit {

// The files (relative, sorted) that the changed files reach through deps,
// the changed ones among them.
std::vector<std::string> files_touched(const std::vector<std::string>& changed, const std::vector<ArchDep>& deps);

}  // namespace blit
